#include <inttypes.h>
#include <stdarg.h>
#include <stdio.h>

#include "console.h"
#include "hal_data.h"

#ifndef CONSOLE_RX_BUF_SECTION
#define CONSOLE_RX_BUF_SECTION	".ram_noinit_nocache"
#endif

#ifndef CONSOLE_ICACHE_SECTION
#define CONSOLE_ICACHE_SECTION	".stcm_noinit"
#endif

/* If using __CONSOLE_DEBUG, you must implement output stream by yourself.
 * You can't use C standard output */
#ifndef __CONSOLE_DEBUG
#define __CONSOLE_DEBUG		0
#endif

#if __CONSOLE_DEBUG
#include "utils/log.h"
#define CONSOLE_LOGD(msg, ...)	LOG_D(__FUNCTION__, msg, ##__VA_ARGS__)
#define CONSOLE_LOGI(msg, ...)	LOG_I(__FUNCTION__, msg, ##__VA_ARGS__)
#define CONSOLE_LOGW(msg, ...)	LOG_W(__FUNCTION__, msg, ##__VA_ARGS__)
#define CONSOLE_LOGE(msg, ...)	LOG_E(__FUNCTION__, msg, ##__VA_ARGS__)
#else
#define CONSOLE_LOGD(msg, ...)
#define CONSOLE_LOGI(msg, ...)
#define CONSOLE_LOGW(msg, ...)
#define CONSOLE_LOGE(msg, ...)
#endif

/*********************************************************************************************************************
 * Different IO implement may need different extern function, variables or some struct. Defined here
 *********************************************************************************************************************/
#if CONSOLE_CFG_USE_UART

static uint8_t s_rx_buf[CONSOLE_CFG_RX_BUF_SIZE] __attribute__((section(CONSOLE_RX_BUF_SECTION)));
static volatile uint32_t s_head_index;
static volatile uint32_t s_tail_index;

#endif

#if CONSOLE_CFG_USE_USB

union USB_GenericStatus{
	uint16_t val;
	struct {
		uint16_t apply_read : 1;
		uint16_t apply_write : 1;
		uint16_t attach : 1;
		uint16_t irq_detect : 1;
		uint16_t ready : 1;
		uint16_t read_done : 1;
		uint16_t write_done : 1;
		uint16_t : 9;
	} b;
};

static union USB_GenericStatus s_usb_generic_status;
static usb_pcdc_linecoding_t s_usb_line_coding;

static uint8_t s_wfifo[CONSOLE_CFG_USB_FIFO_LEN][CONSOLE_CFG_USB_PACK_SIZE] __attribute__((aligned(4)));
static uint32_t s_wfifo_pos;
static uint32_t s_wfifo_each_len[CONSOLE_CFG_USB_FIFO_LEN];

static uint8_t s_rfifo[CONSOLE_CFG_USB_FIFO_LEN][CONSOLE_CFG_USB_PACK_SIZE] __attribute__((aligned(4)));
static uint32_t s_rhead;
static uint32_t s_rtail;
static uint32_t s_rfifo_each_len[CONSOLE_CFG_USB_FIFO_LEN];

static void usbEventCheck(void);
static void usbRead(void);
static void usbWaitWriteDone(void);
static void usbWrite(void);

#endif /* #if CONSOLE_CFG_USE_USB */

#if CONSOLE_CFG_USE_RPMSG

/* First, decide who is the printer */
#if CONSOLE_CFG_USE_RTT || CONSOLE_CFG_USE_UART || CONSOLE_CFG_USE_USB || CONSOLE_CFG_USE_LCD || CONSOLE_CFG_USE_CUSTOM
#define I_AM_PRINTER	1
#else
#define I_AM_PRINTER	0
#endif

#if _RA_CORE == CPU0
#define IPC_INSTANCE	CONSOLE_CFG_IPC1_INSTANCE
#else
#define IPC_INSTANCE	CONSOLE_CFG_IPC0_INSTANCE
#endif

#define IPC_MSG_ACK				0xFFEE0000
#define IPC_MSG_BUSY			0xFFEE0001
#define IPC_MSG_CONFIRM			0xFFEE0002
#define IPC_MSG_ERROR			0xFFEE0003
#define IPC_MSG_GET				0xFFEE0004
#define IPC_MSG_GET_ICACHE		0xFFEE0005
#define IPC_MSG_GET_OCACHE		0xFFEE0006
#define IPC_MSG_QUERY			0xFFEE0007
#define IPC_MSG_READY			0xFFEE0008
#define IPC_MSG_RECEIVE			0xFFEE0009
#define IPC_MSG_RESET			0xFFEE000A
#define IPC_MSG_SEND			0xFFEE000B
#define IPC_MSG_VALID_ICACHE	0xFFEE000C
#define IPC_MSG_VALID_OCACHE	0xFFEE000D

#define IO_LOCK_TAKE(io)		while (io->lock) { R_BSP_SoftwareDelay(10, BSP_DELAY_UNITS_MICROSECONDS); } io->lock = 1;
#define IO_LOCK_GIVE(io)		io->lock = 0
#define IO_ASSERT_HEAD(io)		if (io->head == CONSOLE_CFG_RPMSG_R_SIZE) { 				\
									io->head = 0;											\
								}															\
								else if (io->head > CONSOLE_CFG_RPMSG_R_SIZE) {				\
									CONSOLE_LOGE("line %u: head out of range", __LINE__);	\
									io->head = 0;											\
									io->tail = 0;											\
									io->length = 0;											\
								}
#define IO_ASSERT_TAIL(io)		if (io->tail == CONSOLE_CFG_RPMSG_R_SIZE) {					\
									io->tail = 0;											\
								}															\
								else if (io->tail > CONSOLE_CFG_RPMSG_R_SIZE) {				\
									CONSOLE_LOGE("line %u: tail out of range", __LINE__);	\
									io->head = 0;											\
									io->tail = 0;											\
									io->length = 0;											\
								}
#define IO_ASSERT_LENGTH(io)	if (io->length > CONSOLE_CFG_RPMSG_R_SIZE) { 				\
									CONSOLE_LOGE("line %u: length out of range", __LINE__); \
									io->head = 0; 											\
									io->tail = 0; 											\
									io->length = 0; 										\
								}

enum PrinterStatus {
	PRINTER_CONNECT,
	PRINTER_RECEIVE_DATA,
	PRINTER_SEND_DATA,
	PRINTER_UNCONNECT
};

enum RequesterStatus {
	REQUESTER_CONNECT,
	REQUESTER_RECEIVE_DATA,
	REQUESTER_SEND_DATA,
	REQUESTER_UNCONNECT
};

enum StatusMachineConnect {
	CONNECT_SM_DONE,
	CONNECT_SM_GET_ACK,
	CONNECT_SM_VALID_ICACHE,
	CONNECT_SM_VALID_OCACHE,
	CONNECT_SM_WAIT_ACK,
	CONNECT_SM_WAIT_ICACHE,
	CONNECT_SM_WAIT_OCACHE,
	CONNECT_SM_WAIT_IRQ
};

enum StatusMachineSend {
	SEND_SM_DONE,
	SEND_SM_GET_ACK,
	SEND_SM_QUERY,
	SEND_SM_SEND_ADDR,
	SEND_SM_WAIT_ACK
};

struct InputPackage {
	uint32_t lock;
	uint32_t length;
	uint32_t head;
	uint32_t tail;
	char data[CONSOLE_CFG_RPMSG_R_SIZE];
};

struct OutputPackage {
	uint32_t lock : 1;
	uint32_t length : 31;
	char data[CONSOLE_CFG_RPMSG_W_SIZE];
};

struct Printer {
	uint32_t should_handle : 1;
	uint32_t reserved : 31;
	enum PrinterStatus status;
	enum StatusMachineConnect sm_connect;
	enum StatusMachineSend sm_send;
};

struct Requester {
	uint32_t should_handle : 1;
	uint32_t reserved : 31;
	enum RequesterStatus status;
	enum StatusMachineConnect sm_connect;
	enum StatusMachineSend sm_send;
};

#if I_AM_PRINTER

struct ReceiveIndexQueue {
	uint32_t addr[CONSOLE_CFG_RPMSG_W_NUM];
	uint16_t size;
};

static char s_rcache[CONSOLE_CFG_RPMSG_R_CACHE];
static uint16_t s_rcache_length;
static uint16_t s_ihead;
static struct ReceiveIndexQueue s_rec_queue;
static struct Printer s_printer;

#if _RA_CORE == CPU0
/* CPU0 or CPU1 wants to access to another core's tcm, it needs different address
 * CPU0 want to send its dtcm address to CPU1, it must be added with this offset so that CPU1 can access */
#define TCM_OFFSET	0x08020000
static struct InputPackage s_icache[CONSOLE_CFG_RPMSG_R_NUM] __attribute__((section(".dtcm_noinit")));
static struct OutputPackage s_ocache[CONSOLE_CFG_RPMSG_W_NUM] __attribute__((section(".dtcm_noinit")));
#else
/* CPU1 want to send its stcm address to CPU0, it must be added with this offset so that CPU0 can access */
#define TCM_OFFSET	0x0A010000
static struct InputPackage s_icache[CONSOLE_CFG_RPMSG_R_NUM] __attribute__((section(CONSOLE_ICACHE_SECTION)));
static struct OutputPackage s_ocache[CONSOLE_CFG_RPMSG_W_NUM] __attribute__((section(".stcm_noinit")));
#endif

#else

#if _RA_CORE == CPU0
/* CPU0 want to send CPU1's stcm address to CPU1, it must be subtracted this offset so that CPU1 can access */
#define TCM_OFFSET	0x0A010000
#else
/* CPU1 want to send CPU0's dtcm address to CPU0, it must be subtracted this offset so that CPU0 can access */
#define TCM_OFFSET	0x08020000
#endif

struct ReceiveIndexQueue {
	uint32_t addr[CONSOLE_CFG_RPMSG_R_NUM];
	uint16_t size;
};

static uint16_t s_otail;
static uint16_t s_ohead;
static struct ReceiveIndexQueue s_rec_queue;
static struct Requester s_requester;
static struct OutputPackage *s_ocache = NULL;
static struct InputPackage *s_icache = NULL;

#endif /* #if I_AM_PRINTER */

static void copyToIP0(uint16_t index, uint32_t ip0_free);
static void copyToPreviousIP(uint16_t index, bool *should_retry);
static void smConnectInIPCMsg(uint32_t msg);
static void smSendInIPCMsg(uint32_t msg);

#if I_AM_PRINTER
static void smConnectInIPCIrq(void);
#endif

#elif CONSOLE_CFG_USE_LCD /* #if CONSOLE_CFG_USE_RPMSG */

extern void CONSOLE_LCD_Putchar(char ch);

#endif /* #if CONSOLE_CFG_USE_RPMSG */

#ifndef I_AM_PRINTER
#define I_AM_PRINTER 0
#endif

/*********************************************************************************************************************
 * Different complier require different functions to be rewritten. Defined here
 *********************************************************************************************************************/
#if defined(__ARMCOMPILER_VERSION)

int fputc(int ch, FILE *f)
{
	(void)f;
	
#if CONSOLE_CFG_USE_RTT
    SEGGER_RTT_PutChar(CONSOLE_CFG_RTT_INDEX, ch);
#elif CONSOLE_CFG_USE_UART
    sci_b_uart_instance_ctrl_t *ctrl = (sci_b_uart_instance_ctrl_t *)CONSOLE_CFG_UART_INSTANCE.p_ctrl;
	if (ch == '\n') {
		ctrl->p_reg->TDR_BY = '\r';
		while ((ctrl->p_reg->CSR & R_SCI_B0_CSR_TDRE_Msk) == 0) {}
	}
    ctrl->p_reg->TDR_BY = (uint8_t)ch;
    while ((ctrl->p_reg->CSR & R_SCI_B0_CSR_TDRE_Msk) == 0) {}
#elif CONSOLE_CFG_USE_USB
    /* TODO Wait implementation */
#elif CONSOLE_CFG_USE_RPMSG
    /* TODO Wait implementation */
#elif CONSOLE_CFG_USE_LCD
    CONSOLE_LCD_Putchar((char)ch);
#elif CONSOLE_CFG_USE_CUSTOM
    CONSOLE_PutChar(ch);
#endif
		
	return 0;
}

/* These case don't have input, so always return 0 */
#if CONSOLE_CFG_USE_LCD
int fgetc(FILE *f)
{
	(void)f;

	return 0;
}
#else
int fgetc(FILE *f)
{
	(void)f;
	
	char c;

	while (CONSOLE_HasData() == 0) {
	#ifdef __OPTIMIZE__
		__nop();
	#endif
	}
	CONSOLE_Read(&c, 1);

	return c;
}
#endif

#elif defined(__clang_version__)

static int __fputc(char ch, FILE *f)
{
	(void)ch;
    (void)f;

#if CONSOLE_CFG_USE_RTT
    SEGGER_RTT_PutChar(CONSOLE_CFG_RTT_INDEX, ch);
#elif CONSOLE_CFG_USE_UART
    sci_b_uart_instance_ctrl_t *ctrl = (sci_b_uart_instance_ctrl_t *)CONSOLE_CFG_UART_INSTANCE.p_ctrl;
    if (ch == '\n') {
    	ctrl->p_reg->TDR_BY = '\r';
    	while ((ctrl->p_reg->CSR & R_SCI_B0_CSR_TDRE_Msk) == 0) {}
    }
    ctrl->p_reg->TDR_BY = ch;
    while ((ctrl->p_reg->CSR & R_SCI_B0_CSR_TDRE_Msk) == 0) {}
#elif CONSOLE_CFG_USE_USB
    /* FIFO is full, ignore all data */
    if (s_wfifo_pos >= CONSOLE_CFG_USB_FIFO_LEN) {
    	return -1;
    }
    if (s_wfifo_each_len[s_wfifo_pos] >= CONSOLE_CFG_USB_PACK_SIZE) {
    	s_wfifo_pos++;
    	if (s_wfifo_pos >= CONSOLE_CFG_USB_FIFO_LEN) {
    		return -1;
    	}
    }
    s_wfifo[s_wfifo_pos][s_wfifo_each_len[s_wfifo_pos]] = (uint8_t)ch;
    s_wfifo_each_len[s_wfifo_pos]++;
    if (ch == '\n') {
    	s_wfifo_pos++;
    }
#elif CONSOLE_CFG_USE_RPMSG && (I_AM_PRINTER == 0)
    bool notice = false;
    struct OutputPackage *o = NULL;

    if (s_ocache == NULL) {
    	return -1;
    }

    o = &s_ocache[s_otail];
    CONSOLE_LockTake(RPMSG_LOCK_OUTPUT);
    IO_LOCK_TAKE(o);
    __DMB();
    o->data[o->length] = ch;
    o->length++;
    if ((o->length == (CONSOLE_CFG_RPMSG_W_SIZE - 1)) || (ch == '\n')) {
    	o->data[o->length] = '\0';
    	notice = true;
    	s_otail++;
    	if (s_otail == CONSOLE_CFG_RPMSG_W_NUM) {
    		s_otail = 0;
    	}
    	if (s_otail == s_ohead) {
    		s_ohead++;
    	}
    	if (s_ohead == CONSOLE_CFG_RPMSG_W_NUM) {
    		s_ohead = 0;
    	}
    }
    IO_LOCK_GIVE(o);
    CONSOLE_LockGive(RPMSG_LOCK_OUTPUT);

    if (notice && (s_requester.sm_send == SEND_SM_DONE)) {
		s_requester.status = REQUESTER_SEND_DATA;
		s_requester.sm_send = SEND_SM_WAIT_ACK;
		s_requester.should_handle = 1;
		R_IPC_EventGenerate(IPC_INSTANCE.p_ctrl, CONSOLE_CFG_IPC_EVENT);
    }
#elif CONSOLE_CFG_USE_LCD
    CONSOLE_LCD_Putchar(ch);
#elif CONSOLE_CFG_USE_CUSTOM
    CONSOLE_PutChar(ch);
#endif

    return 0;
}

/* These case don't have input, so always return 0 */
#if CONSOLE_CFG_USE_LCD
static int __fgetc(FILE *f)
{
	(void)f;

	return 0;
}
#else
static int __fgetc(FILE *f)
{
	char c;

	(void)f;

	while (CONSOLE_HasData() == 0) {
	/* If use uart and compiler(ATfE 21.1.1) optimize,
	 * the compiler will generate incorrect assembly code here.
	 * So insert an __nop here to modify the behavior of compiler.
	 * See Snipaste_2025-12-23_17-47-24.png */
	#ifdef __OPTIMIZE__
		__nop();
	#endif
	}
	CONSOLE_Read(&c, 1);

	return c;
}
#endif

static FILE __stdio = FDEV_SETUP_STREAM(__fputc, __fgetc, NULL, _FDEV_SETUP_RW);
FILE * const stdin = &__stdio;
FILE * const stdout = &__stdio;
FILE * const stderr = &__stdio;

#else /* #if defined(__ARMCOMPILER_VERSION) this branch is for gcc */

#include <errno.h>
#include <unistd.h>
#include <sys/stat.h>

int _close(int fd);
int _fstat(int fd, struct stat *st);
int _isatty(int fd);
int _lseek(int fd, int ptr, int dir);
int _read(int fd, char *pBuffer, int size);
int _write(int fd, char *pBuffer, int size);

__attribute__((weak)) int _close(int fd)
{
	if (fd >= STDIN_FILENO && fd <= STDERR_FILENO) {
		return 0;
	}

	errno = EBADF;

	return -1;
}

__attribute__((weak)) int _fstat(int fd, struct stat *st)
{
	if (fd >= STDIN_FILENO && fd <= STDERR_FILENO) {
		st->st_mode = S_IFCHR;
	}
	errno = EBADF;

	return 0;
}

__attribute__((weak)) int _isatty(int fd)
{
	if (fd >= STDIN_FILENO && fd <= STDERR_FILENO) {
		return 1;
	}

	errno = EBADF;

	return 0;
}

__attribute__((weak)) int _lseek(int fd, int ptr, int dir)
{
	(void)fd;
	(void)ptr;
	(void)dir;

	errno = EBADF;

	return -1;
}

/* These case don't have input, so always return 0 */
#if CONSOLE_CFG_USE_LCD
int _read(int fd, char *pBuffer, int size)
{
	(void)fd;
	(void)pBuffer;
	(void)size;

	return -1;
}
#else
int _read(int fd, char *pBuffer, int size)
{
	unsigned r;

	unsigned have_read = 0;
	unsigned target = (unsigned)size;
	char *ptr = pBuffer;

	(void)fd;

	while (have_read < target) {
		while (CONSOLE_HasData() == 0) {
		#ifdef __OPTIMIZE__
			__NOP();
		#endif
		}
		r = CONSOLE_Read(ptr, target);
		have_read += r;
	}

	return size;
}
#endif

int _write(int fd, char *pBuffer, int size)
{
	(void)fd;
	(void)size;

#if CONSOLE_CFG_USE_RTT
	if (size > 0) {
		SEGGER_RTT_Write(CONSOLE_CFG_RTT_INDEX, pBuffer, (unsigned)size);
	}
#elif CONSOLE_CFG_USE_UART
    sci_b_uart_instance_ctrl_t *ctrl = (sci_b_uart_instance_ctrl_t *)CONSOLE_CFG_UART_INSTANCE.p_ctrl;
    for (int i = 0; i < size; i++) {
    	if (pBuffer[i] == '\n') {
			ctrl->p_reg->TDR_BY = '\r';
			while ((ctrl->p_reg->CSR & R_SCI_B0_CSR_TDRE_Msk) == 0) {}
		}
		ctrl->p_reg->TDR_BY = (uint8_t)pBuffer[i];
		while ((ctrl->p_reg->CSR & R_SCI_B0_CSR_TDRE_Msk) == 0) {}
    }
#elif CONSOLE_CFG_USE_USB
    /* TODO Wait implementation */
#elif CONSOLE_CFG_USE_RPMSG && (I_AM_PRINTER == 0)
    int i;

    char *pch = pBuffer;
    int repeat = size / CONSOLE_CFG_RPMSG_W_SIZE;
    int remain = size % CONSOLE_CFG_RPMSG_W_SIZE;
    struct OutputPackage *o = NULL;

    if (s_ocache == NULL) {
    	return -1;
    }

    __DMB();
    CONSOLE_LockTake(RPMSG_LOCK_OUTPUT);
    o = &s_ocache[s_otail];

    for (i = 0; i < repeat; i++) {
    	IO_LOCK_TAKE(o);
    	memcpy(o->data, pch, CONSOLE_CFG_RPMSG_W_SIZE);
    	o->length = CONSOLE_CFG_RPMSG_W_SIZE;
    	IO_LOCK_GIVE(o);
    	s_otail++;
    	if (s_otail == CONSOLE_CFG_RPMSG_W_NUM) {
    		s_otail = 0;
    	}
    	if (s_otail == s_ohead) {
    		s_ohead++;
    	}
    	if (s_ohead == CONSOLE_CFG_RPMSG_W_NUM) {
    		s_ohead = 0;
    	}
    	o = &s_ocache[s_otail];
    	pch = &pch[CONSOLE_CFG_RPMSG_W_SIZE];
    }

    if (remain > 0) {
		o = &s_ocache[s_otail];
		IO_LOCK_TAKE(o);
		memcpy(o->data, pch, remain);
		o->length = (uint32_t)remain;
		IO_LOCK_GIVE(o);
		s_otail++;
		if (s_otail == CONSOLE_CFG_RPMSG_W_NUM) {
			s_otail = 0;
		}
		if (s_otail == s_ohead) {
			s_ohead++;
		}
		if (s_ohead == CONSOLE_CFG_RPMSG_W_NUM) {
			s_ohead = 0;
		}
    }

    CONSOLE_LockGive(RPMSG_LOCK_OUTPUT);

    /* Only allow new transmissions to be initiated when in a idle state. */
    if (s_requester.status == REQUESTER_CONNECT) {
		s_requester.status = REQUESTER_SEND_DATA;
		s_requester.sm_send = SEND_SM_WAIT_ACK;
		s_requester.should_handle = 1;
		R_IPC_EventGenerate(IPC_INSTANCE.p_ctrl, CONSOLE_CFG_IPC_EVENT);
    }
#elif CONSOLE_CFG_USE_LCD
    for (int i = 0; i < size; i++) {
    	CONSOLE_LCD_Putchar(pBuffer[i]);
    }
#elif CONSOLE_CFG_USE_CUSTOM
    CONSOLE_PutChar(ch);
#endif

	return size;
}

#endif

/*********************************************************************************************************************
 * Different IO implement. Defined here
 *********************************************************************************************************************/
#if CONSOLE_CFG_USE_RTT

void CONSOLE_Init(void)
{
#if CONSOLE_CFG_RTT_DUAL_CORE == 0
	SEGGER_RTT_Init();
#endif

#if I_AM_PRINTER
	memset(&s_icache, 0, sizeof(s_icache));
	memset(&s_ocache, 0, sizeof(s_ocache));
	memset(&s_rec_queue, 0, sizeof(s_rec_queue));
	s_printer.should_handle = 0;
	s_printer.status = PRINTER_UNCONNECT;
	s_printer.sm_connect = CONNECT_SM_WAIT_IRQ;
#endif
}

#elif CONSOLE_CFG_USE_UART

/**
 * @brief   Checks if at least one character for reading is available at rx buf
 * @return  0: no data, 1: data avaliable
 */
int CONSOLE_HasData(void)
{
    return s_head_index != s_tail_index ? 1 : 0;
}

/**
 * @brief	Init io peripheral
 * @return	0: Success, other: failed
 */
void CONSOLE_Init(void)
{
	memset(s_rx_buf, 0, CONSOLE_CFG_RX_BUF_SIZE);
	s_head_index = 0;
	s_tail_index = 0;
	R_SCI_B_UART_Open(CONSOLE_CFG_UART_INSTANCE.p_ctrl, CONSOLE_CFG_UART_INSTANCE.p_cfg);
#if I_AM_PRINTER
	memset(&s_icache, 0, sizeof(s_icache));
	memset(&s_ocache, 0, sizeof(s_ocache));
	memset(&s_rec_queue, 0, sizeof(s_rec_queue));
	memset(s_rcache, 0, CONSOLE_CFG_RPMSG_R_CACHE);
	s_rcache_length = 0;
	s_printer.status = PRINTER_UNCONNECT;
	s_printer.sm_connect = CONNECT_SM_WAIT_ACK;
	s_printer.sm_send = SEND_SM_DONE;
	s_printer.should_handle = 1;
	R_IPC_EventGenerate(IPC_INSTANCE.p_ctrl, CONSOLE_CFG_IPC_EVENT);
#endif
}

/**
 * @brief   Read data from rx buf
 * @param   buffer Data will be saved here
 * @param   size   Receive size
 * @return  Actual size read
 */
unsigned CONSOLE_Read(void* buffer, unsigned size)
{
    unsigned read_num;
    uint32_t rx_length, remain;

	uint32_t copied = 0;
    uint8_t *p8 = (uint8_t *)buffer;

    if (s_head_index < s_tail_index) {
        rx_length = s_tail_index - s_head_index;
        read_num = rx_length > size ? size : rx_length;
        memcpy(p8, &s_rx_buf[s_head_index], read_num);
        s_head_index += read_num;
    }
    else if (s_head_index == s_tail_index) {
        read_num = 0;
    }
    else {
        rx_length = CONSOLE_CFG_RX_BUF_SIZE - (s_head_index - s_tail_index);
        read_num = rx_length > size ? size : rx_length;

		if (read_num <= (CONSOLE_CFG_RX_BUF_SIZE - s_head_index)) {
			memcpy(p8, &s_rx_buf[s_head_index], read_num);
			s_head_index += read_num;
			if (s_head_index == CONSOLE_CFG_RX_BUF_SIZE) {
				s_head_index = 0;
			}
		}
		else {
			memcpy(p8, &s_rx_buf[s_head_index], CONSOLE_CFG_RX_BUF_SIZE - s_head_index);
			remain = read_num - (CONSOLE_CFG_RX_BUF_SIZE - s_head_index);
			copied = CONSOLE_CFG_RX_BUF_SIZE - s_head_index;

			s_head_index = 0;
			rx_length = s_tail_index;
			read_num = rx_length > remain ? remain : rx_length;
			memcpy(&p8[copied], s_rx_buf, read_num);
			s_head_index += read_num;
		}
    }

    return read_num + copied;
}

void CONSOLE_CFG_UART_CALLBACK(uart_callback_args_t *p_args)
{
    if (p_args->event == UART_EVENT_RX_CHAR) {
        s_rx_buf[s_tail_index] = (uint8_t)p_args->data;
        s_tail_index++;
        if (s_tail_index == CONSOLE_CFG_RX_BUF_SIZE) {
            s_tail_index = 0;
        }
        if (s_tail_index == s_head_index) {
            s_head_index++;
            if (s_head_index == CONSOLE_CFG_RX_BUF_SIZE) {
                s_head_index = 0;
            }
        }
	#if CONSOLE_CFG_USE_RPMSG
        int i;

        struct InputPackage *ip = &s_icache[0];

        if (ip->lock || (ip->length == CONSOLE_CFG_RPMSG_R_SIZE)) {
        	for (i = 0; i < (CONSOLE_CFG_RPMSG_R_NUM - 1); i++) {
        		ip = &s_icache[i];
        		if ((ip->lock == 0) && (ip->length < CONSOLE_CFG_RPMSG_R_SIZE)) {
        			break;
        		}
        		ip = NULL;
        	}
        	if (ip == NULL) {
        		CONSOLE_LOGW("No cache can be written");
        		return;
        	}
        }
        IO_LOCK_TAKE(ip);
		if (ip->tail >= CONSOLE_CFG_RPMSG_R_SIZE) {
			ip->tail = 0;
		}
		ip->data[ip->tail] = (char)p_args->data;
		ip->length++;
		IO_LOCK_GIVE(ip);
	#endif
    }
}

#elif CONSOLE_CFG_USE_USB

static void usbEventCheck(void)
{
	uint16_t request;
	usb_event_info_t usb_event;
	usb_status_t usb_status;

	R_USB_EventGet(&usb_event, &usb_status);
	switch (usb_status) {
	case USB_STATUS_POWERED:
		CONSOLE_LOGD("Powered");
		break;
	case USB_STATUS_DEFAULT:
		CONSOLE_LOGD("Default");
		break;
	case USB_STATUS_ADDRESS:
		CONSOLE_LOGD("Address");
		break;
	case USB_STATUS_CONFIGURED:
		CONSOLE_LOGD("Configured");
		s_usb_generic_status.b.attach = 1;
		s_usb_generic_status.b.ready = 1;
		break;
	case USB_STATUS_SUSPEND:
		CONSOLE_LOGD("Suspend");
		s_usb_generic_status.b.attach = 0;
		s_usb_generic_status.b.ready = 0;
		break;
	case USB_STATUS_RESUME:
		CONSOLE_LOGD("Resume");
		s_usb_generic_status.b.attach = 1;
		break;
	case USB_STATUS_DETACH:
		CONSOLE_LOGD("Detach");
		s_usb_generic_status.b.attach = 0;
		break;
	case USB_STATUS_REQUEST:
		CONSOLE_LOGD("Request");
		request = usb_event.setup.request_type & USB_BREQUEST;
		if (request == USB_PCDC_SET_LINE_CODING) {
			R_USB_PeriControlDataGet(CONSOLE_CFG_USB_INSTANCE.p_ctrl, (uint8_t *)&s_usb_line_coding, 0x07);
		}
		else if (request == USB_PCDC_GET_LINE_CODING) {
			R_USB_PeriControlDataSet(CONSOLE_CFG_USB_INSTANCE.p_ctrl, (uint8_t *)&s_usb_line_coding, 0x07);
		}
		else if (request == USB_PCDC_SET_CONTROL_LINE_STATE) {
			R_USB_PeriControlStatusSet(CONSOLE_CFG_USB_INSTANCE.p_ctrl, USB_SETUP_STATUS_ACK);
		}
		break;
	case USB_STATUS_REQUEST_COMPLETE:
		CONSOLE_LOGD("Request Complete");
		break;
	case USB_STATUS_READ_COMPLETE:
		CONSOLE_LOGD("Read Complete");
		s_usb_generic_status.b.read_done = 1;
		s_usb_generic_status.b.apply_read = 0;
		s_rfifo_each_len[s_rtail] = usb_event.data_size;
		s_rtail++;
		if (s_rtail >= CONSOLE_CFG_USB_FIFO_LEN) {
			s_rtail = 0;
		}
		if (s_rtail == s_rhead) {
			s_rhead++;
		}
		if (s_rhead >= CONSOLE_CFG_USB_FIFO_LEN) {
			s_rhead = 0;
		}
		break;
	case USB_STATUS_WRITE_COMPLETE:
		CONSOLE_LOGD("Write Complete");
		s_usb_generic_status.b.write_done = 1;
		break;
	case USB_STATUS_BC:
		CONSOLE_LOGD("BC");
		break;
	case USB_STATUS_OVERCURRENT:
		CONSOLE_LOGD("Overcurrent");
		break;
	case USB_STATUS_NOT_SUPPORT:
		break;
	case USB_STATUS_NONE:
		break;
	case USB_STATUS_MSC_CMD_COMPLETE:
		CONSOLE_LOGD("MSC CMD Complete");
		break;
	default:
		break;
	}
}

static void usbRead(void)
{
	fsp_err_t err;

	if (s_usb_generic_status.b.apply_read && (s_usb_generic_status.b.read_done == 0)) {
		return;
	}

	err = R_USB_Read(CONSOLE_CFG_USB_INSTANCE.p_ctrl, &s_rfifo[s_rtail][0], CONSOLE_CFG_USB_PACK_SIZE, USB_CLASS_PCDC);
	if (err) {
		CONSOLE_LOGE("USB Read failed: %" PRIu32, err);
		return;
	}

	s_usb_generic_status.b.apply_read = 1;
	s_usb_generic_status.b.read_done = 0;
}

static void usbWaitWriteDone(void)
{
	while (1) {
		usbEventCheck();
		if (s_usb_generic_status.b.attach == 0) {
			break;
		}
		if (s_usb_generic_status.b.ready == 0) {
			break;
		}
		if (s_usb_generic_status.b.write_done) {
			break;
		}
	}
}

static void usbWrite(void)
{
	fsp_err_t err;

	/* When PC close CDC and USB detach */
	if (s_usb_generic_status.b.apply_write) {
		/* NOTE: Don't close, otherwise USB_Read() will always failed, code: 1500 */
	#if 0
		err = R_USB_Close(CONSOLE_CFG_USB_INSTANCE.p_ctrl);
		if (err) {
			CONSOLE_LOGE("USB Close failed: %" PRIu32, err);
			/* Not clear apply_write, so it will retry when next exec to here */
			return;
		}
		err = R_USB_Open(CONSOLE_CFG_USB_INSTANCE.p_ctrl, CONSOLE_CFG_USB_INSTANCE.p_ctrl);
		if (err) {
			CONSOLE_LOGE("USB Open failed: %" PRIu32, err);
			/* Not clear apply_write, so it will retry when next exec to here */
			return;
		}
	#endif
		s_usb_generic_status.b.apply_write = 0;
		return;
	}

	if (s_wfifo_pos) {
		s_usb_generic_status.b.apply_write = 1;
		s_usb_generic_status.b.write_done = 0;
		err = R_USB_Write(CONSOLE_CFG_USB_INSTANCE.p_ctrl, &s_wfifo[s_wfifo_pos - 1][0], s_wfifo_each_len[s_wfifo_pos - 1], USB_CLASS_PCDC);
		switch (err) {
		case FSP_ERR_USB_BUSY:
			CONSOLE_LOGW("USB Busy");
			s_usb_generic_status.b.apply_write = 0;
			break;
		case FSP_ERR_USB_FAILED:
			CONSOLE_LOGE("USB Failed");
			s_usb_generic_status.b.apply_write = 0;
			break;
		case FSP_SUCCESS:
			usbWaitWriteDone();
			if (s_usb_generic_status.b.write_done) {
				s_usb_generic_status.b.apply_write = 0;
				s_wfifo_each_len[s_wfifo_pos - 1] = 0;
				s_wfifo_pos--;
			}
			else {
				CONSOLE_LOGE("Data not wrie done");
				if (s_usb_generic_status.b.attach == 0) {
					CONSOLE_LOGI("USB deattach");
				}
			}
			break;
		default:
			CONSOLE_LOGW("Uncheck return: %" PRIu32, err);
			break;
		}
	}
}

int CONSOLE_HasData(void)
{
	return s_rhead != s_rtail ? 1 : 0;
}

void CONSOLE_Init(void)
{
	s_usb_generic_status.val = 0;
	s_wfifo_pos = 0;
	s_rhead = 0;
	s_rtail = 0;
	memset(s_wfifo, 0, sizeof(s_wfifo));
	memset(s_wfifo_each_len, 0, sizeof(s_wfifo_each_len));
	memset(s_rfifo, 0, sizeof(s_rfifo));
	memset(s_rfifo_each_len, 0, sizeof(s_rfifo_each_len));

	R_USB_Open(CONSOLE_CFG_USB_INSTANCE.p_ctrl, CONSOLE_CFG_USB_INSTANCE.p_cfg);
}

unsigned CONSOLE_Read(void* buffer, unsigned size)
{
	uint32_t i, j;
	uint32_t read_num, copied;

	uint32_t rx_length = 0;
	uint8_t *p8 = (uint8_t *)buffer;

	if ((buffer == NULL) || (size == 0)) {
		return 0;
	}

	if (s_rhead == s_rtail) {
		return 0;
	}

	if (s_rhead < s_rtail) {
		for (i = s_rhead; i < s_rtail; i++) {
			rx_length += s_rfifo_each_len[i];
		}
		read_num = rx_length > size ? size : rx_length;
		copied = read_num;

		i = s_rhead;
		while (read_num) {
			if (read_num < s_rfifo_each_len[i]) {
				memcpy(p8, &s_rfifo[i][0], read_num);
				/* Move remain data to its start position */
				for (j = 0; j < (s_rfifo_each_len[i] - read_num); j++) {
					s_rfifo[i][j] = s_rfifo[i][j + read_num];
				}
				s_rfifo_each_len[i] -= read_num;
				read_num = 0;
			}
			else {
				memcpy(p8, &s_rfifo[i][0], s_rfifo_each_len[i]);
				p8 = &p8[s_rfifo_each_len[i]];
				s_rhead++;
				read_num -= s_rfifo_each_len[i];
				s_rfifo_each_len[i] = 0;
			}
			i++;
		}
	}
	else {
		for (i = s_rhead; i < CONSOLE_CFG_USB_FIFO_LEN; i++) {
			rx_length += s_rfifo_each_len[i];
		}
		for (i = 0; i < s_rtail; i++) {
			rx_length += s_rfifo_each_len[i];
		}
		read_num = rx_length > size ? size : rx_length;
		copied = read_num;

		i = s_rhead;
		while (read_num) {
			if (read_num < s_rfifo_each_len[i]) {
				memcpy(p8, &s_rfifo[i][0], read_num);
				/* Move remain data to its start position */
				for (j = 0; j < (s_rfifo_each_len[i] - read_num); j++) {
					s_rfifo[i][j] = s_rfifo[i][j + read_num];
				}
				s_rfifo_each_len[i] -= read_num;
				read_num = 0;
			}
			else {
				memcpy(p8, &s_rfifo[i][0], s_rfifo_each_len[i]);
				p8 = &p8[s_rfifo_each_len[i]];
				s_rhead++;
				read_num -= s_rfifo_each_len[i];
				s_rfifo_each_len[i] = 0;
			}
			i++;

			if (s_rhead >= CONSOLE_CFG_USB_FIFO_LEN) {
				s_rhead = 0;
				i = 0;
			}
		}
	}

	return copied;
}

void CONSOLE_Task(void)
{
	usbEventCheck();

	if (s_usb_generic_status.b.ready) {
		usbWrite();
		usbRead();
	}
}

#elif CONSOLE_CFG_USE_LCD

extern void CONSOLE_LCD_Init(void);

int CONSOLE_HasData(void)
{
	return 0;
}

void CONSOLE_Init(void)
{
	CONSOLE_LCD_Init();
#if I_AM_PRINTER
	memset(&s_icache, 0, sizeof(s_icache));
	memset(&s_ocache, 0, sizeof(s_ocache));
	memset(&s_rec_queue, 0, sizeof(s_rec_queue));
	s_printer.status = PRINTER_UNCONNECT;
	s_printer.sm_connect = CONNECT_SM_WAIT_ACK;
	s_printer.sm_send = SEND_SM_DONE;
	s_printer.should_handle = 1;
	R_IPC_EventGenerate(IPC_INSTANCE.p_ctrl, CONSOLE_CFG_IPC_EVENT);
	CONSOLE_LOGD("Generate IPC event");
#endif
}

unsigned CONSOLE_Read(void* buffer, unsigned size)
{
	(void)buffer;
	(void)size;

	return 0;
}

#elif CONSOLE_CFG_USE_RPMSG && (I_AM_PRINTER == 0)

int CONSOLE_HasData(void)
{
	if (s_requester.status != REQUESTER_UNCONNECT) {
		return 0;
	}
	if (s_icache == NULL) {
		return 0;
	}

	return s_icache->length ? 1 : 0;
}

void CONSOLE_Init(void)
{
	memset(&s_rec_queue, 0, sizeof(s_rec_queue));
	s_requester.status = REQUESTER_UNCONNECT;
	s_requester.sm_connect = CONNECT_SM_WAIT_IRQ;
	s_requester.sm_send = SEND_SM_DONE;
	s_requester.should_handle = 0;
	CONSOLE_LOGD("Wait printer connect");
}

bool CONSOLE_IsConnect(void)
{
	if (s_requester.status == REQUESTER_UNCONNECT) {
		return false;
	}
	else {
		return true;
	}
}

unsigned CONSOLE_Read(void* buffer, unsigned size)
{
	uint32_t t;

	char *p_data = (char *)buffer;
	uint32_t actual_num = 0;

	if (s_requester.status == REQUESTER_UNCONNECT) {
		return 0;
	}
	if (s_icache == NULL) {
		return 0;
	}
	if ((buffer == NULL) || (size == 0)) {
		return 0;
	}
	if (s_icache->length == 0) {
		return 0;
	}

	/* Printer is operating s_icache, return, don't block */
	if (s_icache->lock) {
		return 0;
	}

	CONSOLE_LockTake(RPMSG_LOCK_INPUT);
	IO_LOCK_TAKE(s_icache);

	if (s_icache->length < size) {
		actual_num = s_icache->length;
		if ((s_icache->head + s_icache->length) < CONSOLE_CFG_RPMSG_R_SIZE) {
			memcpy(p_data, &s_icache[s_icache->head], s_icache->length);
		}
		else {
			t = CONSOLE_CFG_RPMSG_R_SIZE - s_icache->head;
			memcpy(p_data, &s_icache->data[s_icache->head], t);
			p_data = &p_data[t];
			memcpy(p_data, s_icache->data, s_icache->length - t);
		}
		s_icache->head = 0;
		s_icache->tail = 0;
		s_icache->length = 0;
	}
	else {
		actual_num = size;
		if ((s_icache->head + size) < CONSOLE_CFG_RPMSG_R_SIZE) {
			memcpy(p_data, &s_icache->data[s_icache->head], size);
			s_icache->head += size;
			s_icache->length -= size;
		}
		else {
			t = CONSOLE_CFG_RPMSG_R_SIZE - s_icache->head;
			memcpy(p_data, &s_icache->data[s_icache->head], t);
			/* Remain bytes */
			t = size - t;
			memcpy(p_data, &s_icache->data, t);
			s_icache->head = t;
			s_icache->length -= size;
		}
	}

	IO_LOCK_GIVE(s_icache);
	CONSOLE_LockGive(RPMSG_LOCK_INPUT);

	return actual_num;
}

void CONSOLE_IPCIrqHandle(void)
{
	switch (s_requester.status) {
	case REQUESTER_CONNECT:
		s_requester.should_handle = 1;
		R_IPC_MessageSend(IPC_INSTANCE.p_ctrl, IPC_MSG_ACK);
		break;
	case REQUESTER_RECEIVE_DATA:
		break;
	case REQUESTER_SEND_DATA:
		break;
	case REQUESTER_UNCONNECT:
		if (s_requester.sm_connect == CONNECT_SM_WAIT_IRQ) {
			s_requester.sm_connect = CONNECT_SM_WAIT_ACK;
			s_requester.should_handle = 1;
			R_IPC_MessageSend(IPC_INSTANCE.p_ctrl, IPC_MSG_ACK);
			CONSOLE_LOGD("Get printer IPC IRQ");
		}
		break;
	default:
		break;
	}
}

void CONSOLE_IPCMsgHandle(uint32_t msg)
{
	uint16_t i;

	if (s_requester.should_handle == 0) {
		return;
	}

	switch (s_requester.status) {
	case REQUESTER_CONNECT:
		switch (msg) {
		case IPC_MSG_QUERY:
			R_IPC_MessageSend(IPC_INSTANCE.p_ctrl, IPC_MSG_READY);
			break;
		case IPC_MSG_SEND:
			s_requester.status = REQUESTER_RECEIVE_DATA;
			R_IPC_MessageSend(IPC_INSTANCE.p_ctrl, IPC_MSG_ACK);
			break;
		default:
			break;
		}
		break;
	case REQUESTER_RECEIVE_DATA:
		s_rec_queue.addr[s_rec_queue.size] = msg;
		s_rec_queue.size++;
		if (s_rec_queue.size == CONSOLE_CFG_RPMSG_R_NUM) {
			s_rec_queue.size--;
			for (i = 1; i < (CONSOLE_CFG_RPMSG_R_NUM - 1); i++) {
				s_rec_queue.addr[i] = s_rec_queue.addr[i - 1];
			}
		}
		s_requester.should_handle = 0;
		s_requester.status = REQUESTER_CONNECT;
		break;
	case REQUESTER_SEND_DATA:
		smSendInIPCMsg(msg);
		break;
	case REQUESTER_UNCONNECT:
		smConnectInIPCMsg(msg);
		break;
	default:
		break;
	}
}

/**
 * @breif	Call this function in a thread when using RTOS.
 * 			Or call it in main loop when in bare metal project.
 * @detail	Handle the packets that were not transmitted because CPU1 was busy
 * 			and handle receiving transmition.
 * 			When there are both untransmitted outputs and received transactions, prioritize the outputs.
 */
void CONSOLE_Task(void)
{
	if (s_requester.status != REQUESTER_CONNECT) {
		return;
	}

	if (s_otail != s_ohead) {
		s_requester.status = REQUESTER_SEND_DATA;
		s_requester.sm_send = SEND_SM_WAIT_ACK;
		s_requester.should_handle = 1;
		R_IPC_EventGenerate(IPC_INSTANCE.p_ctrl, CONSOLE_CFG_IPC_EVENT);
	}
}

void CONSOLE_LockGive(CONSOLE_RPMSGLockEnum elock) __attribute__((weak));
void CONSOLE_LockGive(CONSOLE_RPMSGLockEnum elock)
{
	(void)elock;

	__enable_irq();
}

void CONSOLE_LockTake(CONSOLE_RPMSGLockEnum elock) __attribute__((weak));
void CONSOLE_LockTake(CONSOLE_RPMSGLockEnum elock)
{
	(void)elock;

	__disable_irq();
}

static void smConnectInIPCMsg(uint32_t msg)
{
	switch (s_requester.sm_connect) {
	case CONNECT_SM_DONE:
		break;
	case CONNECT_SM_VALID_ICACHE:
		switch (msg) {
		case IPC_MSG_ACK:
			R_IPC_MessageSend(IPC_INSTANCE.p_ctrl, (uint32_t)s_icache);
			break;
		case IPC_MSG_CONFIRM:
			s_requester.should_handle = 0;
			s_requester.sm_connect = CONNECT_SM_DONE;
			s_requester.status = REQUESTER_CONNECT;
			R_IPC_MessageSend(IPC_INSTANCE.p_ctrl, IPC_MSG_CONFIRM);
			CONSOLE_LOGD("ICache confirm, connected");
			break;
		case IPC_MSG_ERROR:
			s_requester.sm_connect = CONNECT_SM_WAIT_ICACHE;
			R_IPC_MessageSend(IPC_INSTANCE.p_ctrl, IPC_MSG_GET_ICACHE);
			break;
		default:
			break;
		}
		break;
	case CONNECT_SM_VALID_OCACHE:
		switch (msg) {
		case IPC_MSG_ACK:
			R_IPC_MessageSend(IPC_INSTANCE.p_ctrl, (uint32_t)s_ocache);
			break;
		case IPC_MSG_CONFIRM:
			CONSOLE_LOGD("OCache confirm");
			s_requester.sm_connect = CONNECT_SM_WAIT_ICACHE;
			R_IPC_MessageSend(IPC_INSTANCE.p_ctrl, IPC_MSG_GET_ICACHE);
			break;
		case IPC_MSG_ERROR:
			s_requester.sm_connect = CONNECT_SM_WAIT_OCACHE;
			R_IPC_MessageSend(IPC_INSTANCE.p_ctrl, IPC_MSG_GET_OCACHE);
			break;
		default:
			break;
		}
		break;
	case CONNECT_SM_WAIT_ACK:
		if (msg == IPC_MSG_ACK) {
			s_requester.sm_connect = CONNECT_SM_WAIT_OCACHE;
			R_IPC_MessageSend(IPC_INSTANCE.p_ctrl, IPC_MSG_GET_OCACHE);
		}
		else {
			R_IPC_MessageSend(IPC_INSTANCE.p_ctrl, IPC_MSG_ACK);
		}
		break;
	case CONNECT_SM_WAIT_ICACHE:
		s_icache = (struct InputPackage *)msg;
		s_requester.sm_connect = CONNECT_SM_VALID_ICACHE;
		R_IPC_MessageSend(IPC_INSTANCE.p_ctrl, IPC_MSG_VALID_ICACHE);
		break;
	case CONNECT_SM_WAIT_OCACHE:
		s_ocache = (struct OutputPackage *)msg;
		s_requester.sm_connect = CONNECT_SM_VALID_OCACHE;
		R_IPC_MessageSend(IPC_INSTANCE.p_ctrl, IPC_MSG_VALID_OCACHE);
		break;
	default:
		break;
	}
}

static void smSendInIPCMsg(uint32_t msg)
{
	switch (s_requester.sm_send) {
	case SEND_SM_DONE:
		break;
	case SEND_SM_GET_ACK:
		if (msg == IPC_MSG_ACK) {
			s_requester.sm_send = SEND_SM_SEND_ADDR;
			R_IPC_MessageSend(IPC_INSTANCE.p_ctrl, (uint32_t)&s_ocache[s_ohead] - TCM_OFFSET);
			s_ohead++;
			if (s_ohead == CONSOLE_CFG_RPMSG_W_NUM) {
				s_ohead = 0;
			}
		}
		else {
			/* Reset status machine, let next CONSOLE_Task() or stdout trigger transmission */
			s_requester.status = REQUESTER_CONNECT;
			s_requester.sm_send = SEND_SM_DONE;
			s_requester.should_handle = 0;
			/* Let printer set should_handle = 0 */
			R_IPC_MessageSend(IPC_INSTANCE.p_ctrl, IPC_MSG_RESET);
		}
		break;
	case SEND_SM_QUERY:
		if (msg == IPC_MSG_READY) {
			s_requester.sm_send = SEND_SM_GET_ACK;
			R_IPC_MessageSend(IPC_INSTANCE.p_ctrl, IPC_MSG_SEND);
		}
		else {
			/* Reset status machine, let next CONSOLE_Task() or stdout trigger transmission */
			s_requester.status = REQUESTER_CONNECT;
			s_requester.sm_send = SEND_SM_DONE;
			s_requester.should_handle = 0;
			/* Let printer set should_handle = 0 */
			R_IPC_MessageSend(IPC_INSTANCE.p_ctrl, IPC_MSG_RESET);
		}
		break;
	case SEND_SM_SEND_ADDR:
		if (msg == IPC_MSG_GET) {
			if (s_ohead == s_otail) {
				s_requester.should_handle = 0;
				s_requester.status = REQUESTER_CONNECT;
				s_requester.sm_send = SEND_SM_DONE;
			}
			else {
				s_requester.sm_send = SEND_SM_WAIT_ACK;
				R_IPC_EventGenerate(IPC_INSTANCE.p_ctrl, CONSOLE_CFG_IPC_EVENT);
			}
		}
		else {
			/* TODO Not sure how to confirm what data the printer is receiving */
			CONSOLE_LOGW("Error occur, data may uncorrect");
			/* Reset status machine, let next CONSOLE_Task() or stdout trigger transmission */
			s_requester.status = REQUESTER_CONNECT;
			s_requester.sm_send = SEND_SM_DONE;
			s_requester.should_handle = 0;
			/* Let printer set should_handle = 0 */
			R_IPC_MessageSend(IPC_INSTANCE.p_ctrl, IPC_MSG_RESET);
		}
		break;
	case SEND_SM_WAIT_ACK:
		if (msg == IPC_MSG_ACK) {
			s_requester.sm_send = SEND_SM_QUERY;
			R_IPC_MessageSend(IPC_INSTANCE.p_ctrl, IPC_MSG_QUERY);
		}
		else {
			/* Reset status machine, let next CONSOLE_Task() or stdout trigger transmission */
			s_requester.status = REQUESTER_CONNECT;
			s_requester.sm_send = SEND_SM_DONE;
			s_requester.should_handle = 0;
			/* Let printer set should_handle = 0 */
			R_IPC_MessageSend(IPC_INSTANCE.p_ctrl, IPC_MSG_RESET);
		}
		break;
	default:
		break;
	}
}

#else /* #if CONSOLE_CFG_USE_RTT this branch is for CONSOLE_CFG_USE_CUSTOM */

int CONSOLE_HasData(void) __attribute__((weak));
int CONSOLE_HasData(void)
{
	return 0;
}

void CONSOLE_Init(void) __attribute__((weak));
void CONSOLE_Init(void)
{}

void CONSOLE_PutChar(char ch) __attribute__((weak));
void CONSOLE_PutChar(char ch)
{
	(void)ch;
}

unsigned CONSOLE_Read(void* buffer, unsigned size) __attribute__((weak));
unsigned CONSOLE_Read(void* buffer, unsigned size)
{
	(void)buffer;
	(void)size;

	return 0;
}

#endif

/* Normally, it's for CONSOLE_CFG_USE_RPMSG and when CPU is CPU1 */
#if I_AM_PRINTER
bool CONSOLE_IsConnect(void)
{
	if (s_printer.status == PRINTER_UNCONNECT) {
		return false;
	}
	else {
		return true;
	}
}

void CONSOLE_IPCIrqHandle(void)
{
	switch (s_printer.status) {
	case PRINTER_CONNECT:
		s_printer.should_handle = 1;
		R_IPC_MessageSend(IPC_INSTANCE.p_ctrl, IPC_MSG_ACK);
		break;
	case PRINTER_RECEIVE_DATA:
	case PRINTER_SEND_DATA:
		R_IPC_MessageSend(IPC_INSTANCE.p_ctrl, IPC_MSG_BUSY);
		break;
	case PRINTER_UNCONNECT:
		smConnectInIPCIrq();
		break;
	default:
		break;
	}
}

void CONSOLE_IPCMsgHandle(uint32_t msg)
{
	uint16_t i;

	if (s_printer.should_handle == 0) {
		return;
	}

	switch (s_printer.status) {
	case PRINTER_CONNECT:
		switch (msg) {
		case IPC_MSG_QUERY:
			R_IPC_MessageSend(IPC_INSTANCE.p_ctrl, IPC_MSG_READY);
			break;
		case IPC_MSG_RESET:
			/* In status PRINTER_CONNECT, printer won't send IPC_MSG_BUSY in any case
			 * So normally printer won't receive a IPC_MSG_RESET */
			CONSOLE_LOGW("Get IPC_MSG_RESET");
			s_printer.should_handle = 0;
			break;
		case IPC_MSG_SEND:
			s_printer.status = PRINTER_RECEIVE_DATA;
			R_IPC_MessageSend(IPC_INSTANCE.p_ctrl, IPC_MSG_ACK);
			break;
		default:
			break;
		}
		break;
	case PRINTER_RECEIVE_DATA:
		if (s_rec_queue.size == CONSOLE_CFG_RPMSG_W_NUM) {
			s_rec_queue.size--;
			for (i = 0; i < (CONSOLE_CFG_RPMSG_W_NUM - 1); i++) {
				s_rec_queue.addr[i] = s_rec_queue.addr[i+1];
			}
		}
		s_rec_queue.addr[s_rec_queue.size] = msg;
		s_rec_queue.size++;
		s_printer.should_handle = 0;
		s_printer.status = PRINTER_CONNECT;
		R_IPC_MessageSend(IPC_INSTANCE.p_ctrl, IPC_MSG_GET);
		break;
	case PRINTER_SEND_DATA:
		smSendInIPCMsg(msg);
		break;
	case PRINTER_UNCONNECT:
		smConnectInIPCMsg(msg);
		break;
	default:
		break;
	}
}

/**
 * @breif	Call this function in a thread when using RTOS.
 * 			Or call it in main loop when in bare metal project.
 * @detail	Handle the packets that were not transmitted because CPU1 was busy
 * 			and handle receiving transmition.
 * 			When there are both untransmitted outputs and received transactions, prioritize the outputs.
 * @detail	About the replication logic for input packages.
 * 			- Requester can only operate s_icache[0], s_icache[1] - s_icache[CONSOLE_CFG_RPMSG_R_SIZE]
 * 			  used to cache new inputs when s_icache[0] is occupied by requester
 * 			- As long as s_icache[0] has free space, copy into s_icache[0] first
 * 			- When there is no free space in s_icache[0], copy and compact forward in order
 */
void CONSOLE_Task(void)
{
	uint16_t i;
	uint32_t ip0_free;

	bool should_retry = false;
	struct OutputPackage *op = NULL;
	struct InputPackage *ip0 = &s_icache[0];

	if ((s_printer.status == PRINTER_RECEIVE_DATA) || (s_printer.status == PRINTER_UNCONNECT)) {
		return;
	}

	if (s_rec_queue.size) {
		for (i = 0; i < s_rec_queue.size; i++) {
			op = (struct OutputPackage *)s_rec_queue.addr[i];
			IO_LOCK_TAKE(op);
		#if defined(__ARMCOMPILER_VERSION)
			for (uint32_t u32i = 0; u32i < op->length; u32i++) {
				fputc(op->data[u32i], NULL);
			}
		#elif defined(__clang_version__)
			for (uint32_t u32i = 0; u32i < op->length; u32i++) {
				__fputc(op->data[u32i], NULL);
			}
		#else
			_write(0, op->data, op->length);
		#endif
			memset(op, 0, sizeof(struct OutputPackage));
			IO_LOCK_GIVE(op);
		}
		s_rec_queue.size = 0;
	}

	if (ip0->lock) {
		return;
	}
	IO_LOCK_TAKE(ip0);
	for (i = 1; i < CONSOLE_CFG_RPMSG_R_NUM; i++) {
		ip0_free = CONSOLE_CFG_RPMSG_R_SIZE - ip0->length;
		if (ip0_free) {
			copyToIP0(i, ip0_free);
		}
		else {
			copyToPreviousIP(i, &should_retry);
			if (should_retry) {
				i--;
			}
		}
	}
	IO_LOCK_GIVE(ip0);
#if CONSOLE_CFG_USE_RTT
	char c;

	bool notice = false;
	struct InputPackage *ip = &s_icache[s_itail];

	if (SEGGER_RTT_HasKey() == 0) {
		return;
	}

	while (SEGGER_RTT_HasData(0)) {
		SEGGER_RTT_Read(0, &c, 1);
		ip->data[ip->length] = c;
		ip->length++;
		if ((ip->length == (CONSOLE_CFG_RPMSG_R_SIZE - 1)) || (c == '\n')) {
			notice = true;
			ip->data[ip->length] = '\0';
			s_itail++;
			if (s_itail == CONSOLE_CFG_RPMSG_R_NUM) {
				s_itail = 0;
			}
			if (s_itail == s_ihead) {
				s_ihead++;
			}
			if (s_ihead == CONSOLE_CFG_RPMSG_R_NUM) {
				s_ihead = 0;
			}
		}
	}

	if (notice && (s_printer.status == PRINTER_CONNECT)) {
		s_printer.should_handle = 1;
		s_printer.status = PRINTER_SEND_DATA;
		s_printer.sm_send = SEND_SM_WAIT_ACK;
		R_IPC_EventGenerate(IPC_INSTANCE.p_ctrl, CONSOLE_CFG_IPC_EVENT);
	}
#endif
}

static void copyToIP0(uint16_t index, uint32_t ip0_free)
{
	uint32_t bytes_tail_to_end;
	uint32_t bytes_head_to_end;

	struct InputPackage *ip = &s_icache[index];
	struct InputPackage *ip0 = &s_icache[0];

	bytes_tail_to_end = CONSOLE_CFG_RPMSG_R_SIZE - ip0->tail;
	bytes_head_to_end = CONSOLE_CFG_RPMSG_R_SIZE - ip->head;
	if (ip->length < ip0_free) {
		if (ip->length < bytes_tail_to_end) {
			if (ip->length < bytes_head_to_end) {
				memcpy(&ip0->data[ip0->tail], &ip->data[ip->head], ip->length);
				ip0->tail += ip->length;
				ip0->length += ip->length;
			}
			else {
				memcpy(&ip0->data[ip0->tail], &ip->data[ip->head], bytes_head_to_end);
				ip0->tail += bytes_head_to_end;
				ip0->length += bytes_head_to_end;
				ip->length -= bytes_head_to_end;
				if (ip->length) {
					memcpy(&ip0->data[ip0->tail], ip->data, ip->length);
					ip0->tail += ip->length;
					ip0->length += ip->length;
				}
			}
		}
		/* ip->length >= bytes_tail_to_end */
		else {
			if (bytes_head_to_end < bytes_tail_to_end) {
				memcpy(&ip0->data[ip0->tail], &ip->data[ip->head], bytes_head_to_end);
				ip0->tail += bytes_head_to_end;
				ip0->length += bytes_head_to_end;
				/* Be equal to: bytes_tail_to_end -= bytes_head_to_end */
				bytes_tail_to_end = CONSOLE_CFG_RPMSG_R_SIZE - ip0->tail;
				ip->head = 0;
				ip->length -= bytes_head_to_end;
				IO_ASSERT_LENGTH(ip);
				/* In this case, ip->length must still larger then bytes_tail_to_end,
				 * because they all subtract bytes_head_to_end at the same time */
				if (bytes_tail_to_end) {
					memcpy(&ip0->data[ip0->tail], ip->data, bytes_tail_to_end);
					ip0->tail = 0;
					ip0->length += bytes_tail_to_end;
					ip->head += bytes_tail_to_end;
					ip->length -= bytes_tail_to_end;
				}
				if (ip->length) {
					memcpy(&ip0->data[ip0->tail], &ip->data[ip->head], ip->length);
					ip0->tail += ip->length;
					ip0->length += ip->length;
					ip->head = 0;
					ip->tail = 0;
					ip->length = 0;
				}
			}
			/* bytes_head_to_end >= bytes_tail_to_end */
			else {
				if (ip->length > bytes_head_to_end) {
					memcpy(&ip0->data[ip0->tail], &ip->data[ip->head], bytes_tail_to_end);
					ip0->tail = 0;
					ip0->length += bytes_tail_to_end;
					ip->head += bytes_tail_to_end;
					ip->length -= bytes_tail_to_end;
					IO_ASSERT_HEAD(ip);
					/* Be equal to: bytes_head_to_end -= bytes_tail_to_end */
					bytes_head_to_end = CONSOLE_CFG_RPMSG_R_SIZE - ip->head;
					if (ip->length) {
						if (ip->head == 0) {
							memcpy(ip0->data, &ip->data[ip->head], ip->length);
							ip0->tail += bytes_head_to_end;
							ip0->length += bytes_head_to_end;
						}
						else {
							memcpy(ip0->data, &ip->data[ip->head], bytes_head_to_end);
							ip0->tail += bytes_head_to_end;
							ip0->length += bytes_head_to_end;
							ip->head = 0;
							ip->length -= bytes_head_to_end;
							if (ip->length) {
								memcpy(&ip0->data[ip0->tail], ip->data, ip->length);
								ip0->tail += ip->length;
								ip0->length += ip->length;
								ip->head = 0;
								ip->tail = 0;
								ip->length = 0;
							}
						}
					}
				}
			}
		}
		ip->head = 0;
		ip->tail = 0;
		ip->length = 0;
	}
	else {
		if (ip0_free < bytes_tail_to_end) {
			if (ip0_free < bytes_head_to_end) {
				memcpy(&ip0->data[ip0->tail], &ip->data[ip->head], ip0_free);
				ip0->tail += ip0_free;
				ip0->length += ip0_free;
				IO_ASSERT_TAIL(ip0);
				IO_ASSERT_LENGTH(ip0);
			}
			else {
				memcpy(&ip0->data[ip0->tail], &ip->data[ip->head], bytes_head_to_end);
				ip0->tail += bytes_head_to_end;
				ip0->length += bytes_head_to_end;
				IO_ASSERT_TAIL(ip0);
				ip0_free -= bytes_head_to_end;
				ip->head = 0;
				ip->length -= bytes_head_to_end;
				if (ip0_free) {
					memcpy(&ip0->data[ip0->tail], ip->data, ip0_free);
					ip0->tail += ip0_free;
					ip0->length += ip0_free;
					IO_ASSERT_LENGTH(ip0);
					ip->head += ip0_free;
					ip->length -= ip0_free;
				}
			}
		}
		/* ip0_free >= bytes_tail_to_end */
		else {
			if (bytes_head_to_end < bytes_tail_to_end) {
				memcpy(&ip0->data[ip0->tail], &ip->data[ip->head], bytes_head_to_end);
				ip0->tail += bytes_head_to_end;
				ip0->length += bytes_head_to_end;
				ip0_free -= bytes_head_to_end;
				bytes_tail_to_end = CONSOLE_CFG_RPMSG_R_SIZE - ip0->tail;
				ip->head = 0;
				ip->length -= bytes_head_to_end;
				IO_ASSERT_LENGTH(ip);
				if (bytes_tail_to_end) {
					memcpy(&ip0->data[ip0->tail], ip->data, bytes_tail_to_end);
					ip0->tail = 0;
					ip0->length += bytes_tail_to_end;
					ip0_free -= bytes_tail_to_end;
					ip->head += bytes_tail_to_end;
					ip->length -= bytes_tail_to_end;
				}
				if (ip0_free) {
					memcpy(&ip0->data[ip0->tail], &ip->data[ip->head], ip0_free);
					ip0->tail += ip->length;
					ip0->length += ip->length;
					ip->head += ip0_free;
					ip->length -= ip0_free;
				}
			}
			/* bytes_head_to_end >= bytes_tail_to_end */
			else {}
		}
	}
}

static void copyToPreviousIP(uint16_t index, bool *should_retry)
{
	uint32_t ip_free;
	uint32_t bytes_tail_to_end;

	struct InputPackage *ip = NULL;
	struct InputPackage *ip_previous = NULL;

	if ((index - 1) == 0) {
		IO_LOCK_GIVE(ip);
	}
	ip_previous = &s_icache[index - 1];
	ip_free = CONSOLE_CFG_RPMSG_R_SIZE - ip_previous->length;
	if (ip_free == 0) {
		IO_LOCK_GIVE(ip);
	}
	if (ip_previous->lock) {
		/* Try again, UART interrupt will not take long time */
		IO_LOCK_GIVE(ip);
		*should_retry = true;
		return;
	}
	IO_LOCK_TAKE(ip_previous);
	bytes_tail_to_end = CONSOLE_CFG_RPMSG_R_SIZE - ip_previous->tail;
	if (ip->length < ip_free) {
		if (ip->length < bytes_tail_to_end) {
			memcpy(&ip_previous->data[ip_previous->tail], &ip->data[ip->head], ip->length);
			ip_previous->tail += ip->length;
			ip_previous->length += ip->length;
			ip->head = 0;
			ip->tail = 0;
			ip->length = 0;
		}
		else {
			memcpy(&ip_previous->data[ip_previous->tail], &ip->data[ip->head], bytes_tail_to_end);
			ip_previous->tail = 0;
			ip_previous->length += bytes_tail_to_end;
			IO_ASSERT_LENGTH(ip_previous);
			ip->head += bytes_tail_to_end;
			IO_ASSERT_HEAD(ip);
			ip->length -= bytes_tail_to_end;
			IO_ASSERT_LENGTH(ip);
			if (ip->length) {
				memcpy(&ip_previous->data[ip_previous->tail], &ip->data[ip->head], ip->length);
				ip_previous->tail += ip->length;
				ip_previous->length += ip->length;
				IO_ASSERT_LENGTH(ip_previous);
				ip->head = 0;
				ip->tail = 0;
				ip->length = 0;
			}
		}
	}
	else {
		memcpy(&ip_previous->data[ip_previous->tail], &ip->data[ip->head], bytes_tail_to_end);
		ip_previous->tail = 0;
		ip_previous->length += bytes_tail_to_end;
		ip_free -= bytes_tail_to_end;
		ip->head += bytes_tail_to_end;
		ip->length -= bytes_tail_to_end;
		/* Write remaining bytes */
		if (ip->length < ip_free) {
			memcpy(&ip_previous->data[ip_previous->tail], &ip->data[ip->head], ip->length);
			ip_previous->tail += ip->length;
			ip_previous->length += ip->length;
			ip->head = 0;
			ip->tail = 0;
			ip->length = 0;
		}
		else {
			memcpy(&ip_previous->data[ip_previous->tail], &ip->data[ip->head], ip_free);
			ip_previous->tail += ip_free;
			ip_previous->length += ip_free;
			ip->head += ip_free;
			ip->length -= ip_free;
		}
	}
	IO_LOCK_GIVE(ip_previous);
}

static void smConnectInIPCIrq(void)
{
	switch (s_printer.sm_connect) {
	case CONNECT_SM_DONE:
		break;
	case CONNECT_SM_WAIT_ACK:
		break;
	case CONNECT_SM_WAIT_IRQ:
		s_printer.should_handle = 1;
		s_printer.sm_connect = CONNECT_SM_WAIT_ACK;
		R_IPC_MessageSend(IPC_INSTANCE.p_ctrl, IPC_MSG_ACK);
		break;
	default:
		break;
	}
}

static void smConnectInIPCMsg(uint32_t msg)
{
	uint32_t icache_addr;
	uint32_t ocache_addr;

	switch (s_printer.sm_connect) {
	case CONNECT_SM_DONE:
		break;
	case CONNECT_SM_GET_ACK:
		switch (msg) {
		case IPC_MSG_CONFIRM:
			s_printer.status = PRINTER_CONNECT;
			s_printer.sm_connect = CONNECT_SM_DONE;
			s_printer.should_handle = 0;
			CONSOLE_LOGD("Connect to requester");
			break;
		case IPC_MSG_GET_ICACHE:
			icache_addr = (uint32_t)&s_icache[0];
			if ((icache_addr >= 0x20000000) && (icache_addr < 0x20010000)) {
				icache_addr += TCM_OFFSET;
			}
			R_IPC_MessageSend(IPC_INSTANCE.p_ctrl, icache_addr);
			break;
		case IPC_MSG_GET_OCACHE:
			ocache_addr = (uint32_t)&s_ocache + TCM_OFFSET;
			R_IPC_MessageSend(IPC_INSTANCE.p_ctrl, ocache_addr);
			break;
		case IPC_MSG_VALID_ICACHE:
			s_printer.sm_connect = CONNECT_SM_VALID_ICACHE;
			R_IPC_MessageSend(IPC_INSTANCE.p_ctrl, IPC_MSG_ACK);
			break;
		case IPC_MSG_VALID_OCACHE:
			s_printer.sm_connect = CONNECT_SM_VALID_OCACHE;
			R_IPC_MessageSend(IPC_INSTANCE.p_ctrl, IPC_MSG_ACK);
			break;
		default:
			R_IPC_MessageSend(IPC_INSTANCE.p_ctrl, IPC_MSG_ERROR);
			break;
		}
		break;
	case CONNECT_SM_VALID_ICACHE:
		s_printer.sm_connect = CONNECT_SM_GET_ACK;
		icache_addr = (uint32_t)&s_icache[0];
		if ((icache_addr >= 0x20000000) && (icache_addr < 0x20010000)) {
			icache_addr += TCM_OFFSET;
		}
		if (msg == icache_addr) {
			R_IPC_MessageSend(IPC_INSTANCE.p_ctrl, IPC_MSG_CONFIRM);
		}
		else {
			R_IPC_MessageSend(IPC_INSTANCE.p_ctrl, IPC_MSG_ERROR);
		}
		break;
	case CONNECT_SM_VALID_OCACHE:
		s_printer.sm_connect = CONNECT_SM_GET_ACK;
		ocache_addr = (uint32_t)&s_ocache + TCM_OFFSET;
		if (msg == ocache_addr) {
			R_IPC_MessageSend(IPC_INSTANCE.p_ctrl, IPC_MSG_CONFIRM);
		}
		else {
			R_IPC_MessageSend(IPC_INSTANCE.p_ctrl, IPC_MSG_ERROR);
		}
		break;
	case CONNECT_SM_WAIT_ACK:
		if (msg == IPC_MSG_ACK) {
			s_printer.sm_connect = CONNECT_SM_GET_ACK;
			R_IPC_MessageSend(IPC_INSTANCE.p_ctrl, IPC_MSG_ACK);
		}
		else {
			R_IPC_MessageSend(IPC_INSTANCE.p_ctrl, IPC_MSG_ERROR);
		}
		break;
	case CONNECT_SM_WAIT_IRQ:
		break;
	default:
		break;
	}
}

static void smSendInIPCMsg(uint32_t msg)
{
	switch (s_printer.sm_send) {
	case SEND_SM_DONE:
		break;
	case SEND_SM_GET_ACK:
		if (msg == IPC_MSG_ACK) {
			s_printer.should_handle = 0;
			s_printer.status = PRINTER_CONNECT;
			s_printer.sm_send = SEND_SM_DONE;
			s_ihead++;
			if (s_ihead == CONSOLE_CFG_RPMSG_R_NUM) {
				s_ihead = 0;
			}
		}
		break;
	case SEND_SM_QUERY:
		switch (msg) {
		case IPC_MSG_BUSY:
			break;
		case IPC_MSG_READY:
			s_printer.sm_send = SEND_SM_GET_ACK;
			R_IPC_MessageSend(IPC_INSTANCE.p_ctrl, IPC_MSG_SEND);
			break;
		default:
			break;
		}
		break;
	case SEND_SM_WAIT_ACK:
		if (msg == IPC_MSG_ACK) {
			s_printer.sm_send = SEND_SM_QUERY;
			R_IPC_MessageSend(IPC_INSTANCE.p_ctrl, IPC_MSG_QUERY);
		}
		break;
	default:
		break;
	}
}

#endif
