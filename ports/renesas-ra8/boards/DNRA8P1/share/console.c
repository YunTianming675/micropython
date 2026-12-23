#include <inttypes.h>
#include <stdarg.h>
#include <stdio.h>

#include "console.h"
#include "hal_data.h"

#if _RA_CORE == CPU0

#ifndef CONSOLE_RX_BUF_SECTION
#define CONSOLE_RX_BUF_SECTION	".ram_noinit_nocache"
#endif

#ifndef CONSOLE_ICACHE_SECTION
#define CONSOLE_ICACHE_SECTION	".dtcm_noinit"
#endif

#ifndef CONSOLE_OCACHE_SECTION
#define CONSOLE_OCACHE_SECTION	".dtcm_noinit"
#endif

#else

#ifndef CONSOLE_RX_BUF_SECTION
#define CONSOLE_RX_BUF_SECTION	".ram_noinit_nocache"
#endif

#ifndef CONSOLE_ICACHE_SECTION
#define CONSOLE_ICACHE_SECTION	".stcm_noinit"
#endif

#ifndef CONSOLE_OCACHE_SECTION
#define CONSOLE_OCACHE_SECTION	".stcm_noinit"
#endif

#endif /* #if_RA_CORE == CPU0 */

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
#define IO_RESET(io)			if (io->length == 0) { io->head = 0; io->tail = 0; }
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
	union {
		uint32_t flags;
		struct {
			uint32_t lock : 1;
			uint32_t : 31;
		};
	};
	uint32_t length;
	uint32_t head;
	uint32_t tail;
	char data[CONSOLE_CFG_RPMSG_R_SIZE];
};

struct OutputPackage {
	union {
		uint32_t flags;
		struct {
			uint32_t lock : 1;
			uint32_t sending : 1;
			uint32_t send_finish : 1;
			uint32_t : 29;
		};
	};
	uint32_t length;
	char data[CONSOLE_CFG_RPMSG_W_SIZE];
};

struct OutputQueue {
	uint32_t head; /* Only printer operates it */
	uint32_t tail; /* Only requester operate it */
	struct OutputPackage packages[CONSOLE_CFG_RPMSG_W_NUM];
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

static const bsp_ipc_semaphore_handle_t sc_input_sem = {
	.semaphore_num = CONSOLE_CFG_IPCSEM_I_NUM
};

static const bsp_ipc_semaphore_handle_t sc_output_sem = {
	.semaphore_num = CONSOLE_CFG_IPCSEM_O_NUM
};

#if I_AM_PRINTER

struct ReceiveIndexQueue {
	uint32_t addr[CONSOLE_CFG_RPMSG_W_NUM];
	uint16_t size;
};

static struct Printer s_printer;

#if CONSOLE_CFG_RPMSG_NO_BLOCK

struct NoBlockOutputBuffer {
	char buffer[CONSOLE_CFG_RPMSG_W_SIZE * 2];
	uint32_t length;
};

static struct NoBlockOutputBuffer s_output_buffer __attribute__((section(CONSOLE_OCACHE_SECTION)));

#endif

#if _RA_CORE == CPU0
/* CPU0 or CPU1 wants to access to another core's tcm, it needs different address
 * CPU0 want to send its dtcm address to CPU1, it must be added with this offset so that CPU1 can access */
#define TCM_OFFSET	0x08020000
static struct InputPackage s_icache[CONSOLE_CFG_RPMSG_R_NUM] __attribute__((section(CONSOLE_ICACHE_SECTION)));
static struct OutputQueue s_oqueue __attribute__((section(CONSOLE_OCACHE_SECTION)));
#else
/* CPU1 want to send its stcm address to CPU0, it must be added with this offset so that CPU0 can access */
#define TCM_OFFSET	0x0A010000
static struct InputPackage s_icache[CONSOLE_CFG_RPMSG_R_NUM] __attribute__((section(CONSOLE_ICACHE_SECTION)));
static struct OutputQueue s_oqueue __attribute__((section(CONSOLE_OCACHE_SECTION)));
#endif

#else

#if _RA_CORE == CPU0
/* CPU0 want to send CPU1's stcm address to CPU1, it must be subtracted this offset so that CPU1 can access */
#define TCM_OFFSET	0x0A010000
#else
/* CPU1 want to send CPU0's dtcm address to CPU0, it must be subtracted this offset so that CPU0 can access */
#define TCM_OFFSET	0x08020000
#endif

static struct Requester s_requester;
static struct InputPackage *s_icache = NULL;
static struct OutputQueue *s_oqueue = NULL;

#endif /* #if I_AM_PRINTER */

static void smConnectInIPCMsg(uint32_t msg);
static void ioCriticalEnter(CONSOLE_RPMSGLockEnum elock);
static void ioCriticalExit(CONSOLE_RPMSGLockEnum elock);
static bool ioCriticalTryEnter(CONSOLE_RPMSGLockEnum elock);
static void ioLock(void *io, CONSOLE_RPMSGLockEnum elock);
static bool ioTryLock(void *io, CONSOLE_RPMSGLockEnum elock);

#if I_AM_PRINTER
static void copyToIP(struct InputPackage *ip_dest, struct InputPackage *ip_src);
static void getAvaliableCopyLength(struct InputPackage *ip_dest, struct InputPackage *ip_src, uint32_t *acl);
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
    static int last_ch = -1;

    sci_b_uart_instance_ctrl_t *ctrl = (sci_b_uart_instance_ctrl_t *)CONSOLE_CFG_UART_INSTANCE.p_ctrl;
    if (last_ch == -1) {
    	ctrl->p_reg->TDR_BY = ch;
    }
    else {
    	if ((ch == '\n') && (last_ch != '\r')) {
    		ctrl->p_reg->TDR_BY = '\r';
    		while ((ctrl->p_reg->CSR & R_SCI_B0_CSR_TDRE_Msk) == 0) {}
    	}
    	ctrl->p_reg->TDR_BY = ch;
    }
    while ((ctrl->p_reg->CSR & R_SCI_B0_CSR_TDRE_Msk) == 0) {}
    last_ch = ch;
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
    bool acquired;
    bool oqueue_is_full;
    uint32_t primask;

    struct OutputPackage *op = NULL;

    if (s_oqueue == NULL) {
    	return -1;
    }

    __DMB();
    CONSOLE_LockTake(RPMSG_LOCK_OUTPUT, &primask);
    if (__get_IPSR() == 0) {
    	ioCriticalEnter(RPMSG_LOCK_OUTPUT);
    	oqueue_is_full = (s_oqueue->tail + 1) % CONSOLE_CFG_RPMSG_W_NUM == s_oqueue->head ? true : false;
    	while (oqueue_is_full) {
    		ioCriticalExit(RPMSG_LOCK_OUTPUT);
    		CONSOLE_LockGive(RPMSG_LOCK_OUTPUT, &primask);
    		R_BSP_SoftwareDelay(10, BSP_DELAY_UNITS_MICROSECONDS);
    		CONSOLE_LockTake(RPMSG_LOCK_OUTPUT, &primask);
    		ioCriticalEnter(RPMSG_LOCK_OUTPUT);
    		oqueue_is_full = (s_oqueue->tail + 1) % CONSOLE_CFG_RPMSG_W_NUM == s_oqueue->head ? true : false;
    	}
    }
    else {
    	acquired = ioCriticalTryEnter(RPMSG_LOCK_OUTPUT);
    	if (acquired == false) {
    		CONSOLE_LockGive(RPMSG_LOCK_OUTPUT, &primask);
    		CONSOLE_LOGE("Get IPC output semaphore failed");
    		return -1;
    	}
    	oqueue_is_full = (s_oqueue->tail + 1) % CONSOLE_CFG_RPMSG_W_NUM == s_oqueue->head ? true : false;
    	if (oqueue_is_full) {
    		ioCriticalExit(RPMSG_LOCK_OUTPUT);
    		CONSOLE_LockGive(RPMSG_LOCK_OUTPUT, &primask);
    		CONSOLE_LOGE("Output queue is full");
    		return -1;
    	}
    }

    op = &s_oqueue->packages[s_oqueue->tail];
    op->data[op->length] = ch;
    op->length++;
    if (op->length >= CONSOLE_CFG_RPMSG_W_SIZE) {
    	s_oqueue->tail++;
    	if (s_oqueue->tail >= CONSOLE_CFG_RPMSG_W_NUM) {
    		s_oqueue->tail = 0;
    	}
    }

    ioCriticalExit(RPMSG_LOCK_OUTPUT);
    CONSOLE_LockGive(RPMSG_LOCK_OUTPUT, &primask);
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
	static int last_end_ch = -1;

	int i;

	if (size < 1) {
		return 0;
	}

    sci_b_uart_instance_ctrl_t *ctrl = (sci_b_uart_instance_ctrl_t *)CONSOLE_CFG_UART_INSTANCE.p_ctrl;
    if (last_end_ch == -1) {
    	ctrl->p_reg->TDR_BY = (uint8_t)pBuffer[0];
    }
    else {
    	if ((pBuffer[0] == '\n') && (last_end_ch != '\r')) {
    		ctrl->p_reg->TDR_BY = '\r';
    		while ((ctrl->p_reg->CSR & R_SCI_B0_CSR_TDRE_Msk) == 0) {}
    	}
    	ctrl->p_reg->TDR_BY = (uint8_t)pBuffer[0];
    }
    while ((ctrl->p_reg->CSR & R_SCI_B0_CSR_TDRE_Msk) == 0) {}

    for (i = 1; i < size; i++) {
    	if ((pBuffer[i] == '\n') && (pBuffer[i - 1] != '\r')) {
			ctrl->p_reg->TDR_BY = '\r';
			while ((ctrl->p_reg->CSR & R_SCI_B0_CSR_TDRE_Msk) == 0) {}
		}
		ctrl->p_reg->TDR_BY = (uint8_t)pBuffer[i];
		while ((ctrl->p_reg->CSR & R_SCI_B0_CSR_TDRE_Msk) == 0) {}
    }
    last_end_ch = pBuffer[i - 1];
#elif CONSOLE_CFG_USE_USB
    /* TODO Wait implementation */
#elif CONSOLE_CFG_USE_RPMSG && (I_AM_PRINTER == 0)
    int i;
    int op_free_length;
    bool acquired;
    bool oqueue_is_full;
    uint32_t primask;

    char *pch = pBuffer;
    int repeat = size / CONSOLE_CFG_RPMSG_W_SIZE;
    int remain = size % CONSOLE_CFG_RPMSG_W_SIZE;
    uint32_t copied_size = 0;
    struct OutputPackage *op = NULL;

    if (s_oqueue == NULL) {
    	return -1;
    }

    __DMB();
    CONSOLE_LockTake(RPMSG_LOCK_OUTPUT, &primask);
    if (__get_IPSR() == 0) {
    	ioCriticalEnter(RPMSG_LOCK_OUTPUT);
    	oqueue_is_full = (s_oqueue->tail + 1) % CONSOLE_CFG_RPMSG_W_NUM == s_oqueue->head ? true : false;
    	while (oqueue_is_full) {
    		ioCriticalExit(RPMSG_LOCK_OUTPUT);
    		CONSOLE_LockGive(RPMSG_LOCK_OUTPUT, &primask);
    		R_BSP_SoftwareDelay(10, BSP_DELAY_UNITS_MICROSECONDS);
    		CONSOLE_LockTake(RPMSG_LOCK_OUTPUT, &primask);
    		ioCriticalEnter(RPMSG_LOCK_OUTPUT);
    		oqueue_is_full = (s_oqueue->tail + 1) % CONSOLE_CFG_RPMSG_W_NUM == s_oqueue->head ? true : false;
    	}
    }
    else {
    	acquired = ioCriticalTryEnter(RPMSG_LOCK_OUTPUT);
    	if (acquired == false) {
    		CONSOLE_LockGive(RPMSG_LOCK_OUTPUT, &primask);
    		CONSOLE_LOGE("Get IPC output semaphore failed");
    		return -1;
    	}
    	oqueue_is_full = (s_oqueue->tail + 1) % CONSOLE_CFG_RPMSG_W_NUM == s_oqueue->head ? true : false;
    	if (oqueue_is_full) {
    		ioCriticalExit(RPMSG_LOCK_OUTPUT);
    		CONSOLE_LockGive(RPMSG_LOCK_OUTPUT, &primask);
    		CONSOLE_LOGE("Output queue is full");
    		return -1;
    	}
    }

    op = &s_oqueue->packages[s_oqueue->tail];
    if (op->length != 0) {
    	op_free_length = CONSOLE_CFG_RPMSG_W_SIZE - op->length;
    	if (op_free_length < size) {
    		memcpy(&op->data[op->length], pch, op_free_length);
    		op->length = CONSOLE_CFG_RPMSG_W_SIZE;
    		copied_size += op_free_length;
    		pch = &pch[op_free_length];
    		s_oqueue->tail++;
    		if (s_oqueue->tail >= CONSOLE_CFG_RPMSG_W_NUM) {
    			s_oqueue->tail = 0;
    		}
    		oqueue_is_full = (s_oqueue->tail + 1) % CONSOLE_CFG_RPMSG_W_NUM == s_oqueue->head ? true : false;

    		size -= op_free_length;
    		repeat = size / CONSOLE_CFG_RPMSG_W_SIZE;
    		remain = size % CONSOLE_CFG_RPMSG_W_SIZE;
    	}
    	else {
    		memcpy(&op->data[op->length], pch, size);
    		op->length += size;
    		copied_size += size;
    		if (op->length >= CONSOLE_CFG_RPMSG_W_SIZE) {
    			s_oqueue->tail++;
    			if (s_oqueue->tail >= CONSOLE_CFG_RPMSG_W_NUM) {
    				s_oqueue->tail = 0;
    			}
    			oqueue_is_full = (s_oqueue->tail + 1) % CONSOLE_CFG_RPMSG_W_NUM == s_oqueue->head ? true : false;
    		}

    		repeat = 0;
    		remain = 0;
    	}
    }

    for (i = 0; (i < repeat) && (oqueue_is_full == false); i++) {
    	op = &s_oqueue->packages[s_oqueue->tail];
    	memcpy(op->data, pch, CONSOLE_CFG_RPMSG_W_SIZE);
    	op->length = CONSOLE_CFG_RPMSG_W_SIZE;
    	copied_size += CONSOLE_CFG_RPMSG_W_SIZE;
    	pch = &pch[CONSOLE_CFG_RPMSG_W_SIZE];
    	s_oqueue->tail++;
    	if (s_oqueue->tail >= CONSOLE_CFG_RPMSG_W_NUM) {
    		s_oqueue->tail = 0;
    	}
    	oqueue_is_full = (s_oqueue->tail + 1) % CONSOLE_CFG_RPMSG_W_NUM == s_oqueue->head ? true : false;
    }

    if ((remain > 0) && (oqueue_is_full == false)) {
		op = &s_oqueue->packages[s_oqueue->tail];
		memcpy(op->data, pch, remain);
		op->length = remain;
		copied_size += remain;
		if (op->length >= CONSOLE_CFG_RPMSG_W_SIZE) {
			s_oqueue->tail++;
			if (s_oqueue->tail >= CONSOLE_CFG_RPMSG_W_NUM) {
				s_oqueue->tail = 0;
			}
		}
    }

    ioCriticalExit(RPMSG_LOCK_OUTPUT);
    CONSOLE_LockGive(RPMSG_LOCK_OUTPUT, &primask);

    i = size - (int)copied_size;
    if (oqueue_is_full && (i != 0)) {
    	CONSOLE_LOGW("%d bytes didn't copy due to queue is full", i);
    }
    size = (int)copied_size;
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
	memset(&s_oqueue, 0, sizeof(s_oqueue));
#if CONSOLE_CFG_RPMSG_NO_BLOCK
	memset(&s_output_buffer, 0, sizeof(s_output_buffer));
#endif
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
        bool acquired;

        int retry = 20;
        struct InputPackage *ip = NULL;

        /* Find the last writing buffer */
        for (i = (CONSOLE_CFG_RPMSG_R_NUM - 1); i >= 0; i--) {
        	ip = &s_icache[i];
        	if (ip->length || ip->lock) {
        		break;
        	}
        }
        if (i < 0) {
        	i = 0;
        }
        if (ip->lock || (ip->length >= CONSOLE_CFG_RPMSG_R_SIZE)) {
        	i++;
        }
        if (i >= CONSOLE_CFG_RPMSG_R_NUM) {
        	CONSOLE_LOGE("No avaliable cache");
        	return;
        }
        ip = &s_icache[i];

        acquired = ioTryLock(ip, RPMSG_LOCK_INPUT);
        while ((acquired == false) && (retry >= 0)) {
        	__NOP();
        	retry--;
        	acquired = ioTryLock(ip, RPMSG_LOCK_INPUT);
        }
        if (acquired == false) {
        	CONSOLE_LOGE("Try get lock failed");
        	return;
        }
		IO_ASSERT_TAIL(ip);
		ip->data[ip->tail] = (char)p_args->data;
		ip->tail++;
		ip->length++;
		IO_LOCK_GIVE(ip);
	#endif
    }

#if CONSOLE_CFG_USE_RPMSG && CONSOLE_CFG_RPMSG_NO_BLOCK
    if (p_args->event == UART_EVENT_TX_COMPLETE) {
    	s_oqueue.packages[s_oqueue.head].send_finish = 1;
    }
#endif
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
	if (s_requester.status == REQUESTER_UNCONNECT) {
		return 0;
	}
	if (s_icache == NULL) {
		return 0;
	}

	return (!s_icache->lock && s_icache->length) ? 1 : 0;
}

void CONSOLE_Init(void)
{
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
	bool acquired;
	uint32_t t;
	uint32_t primask;

	int retry = 20;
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

	CONSOLE_LockTake(RPMSG_LOCK_INPUT, &primask);
	if (__get_IPSR() == 0) {
		ioLock(s_icache, RPMSG_LOCK_INPUT);
	}
	else {
		acquired = ioTryLock(s_icache, RPMSG_LOCK_INPUT);
		while ((acquired == false) && (retry >= 0)) {
			__NOP();
			retry--;
			acquired = ioTryLock(s_icache, RPMSG_LOCK_INPUT);
		}
		if (acquired == false) {
			CONSOLE_LockGive(RPMSG_LOCK_INPUT, &primask);
			CONSOLE_LOGE("Take lock failed");
			return -1;
		}
	}

	if (s_icache->length < size) {
		actual_num = s_icache->length;
		if ((s_icache->head + s_icache->length) < CONSOLE_CFG_RPMSG_R_SIZE) {
			memcpy(p_data, &s_icache->data[s_icache->head], s_icache->length);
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
			p_data = &p_data[t];
			/* Remain bytes */
			t = size - t;
			memcpy(p_data, &s_icache->data, t);
			s_icache->head = t;
			s_icache->length -= size;
		}
	}

	IO_LOCK_GIVE(s_icache);
	CONSOLE_LockGive(RPMSG_LOCK_INPUT, &primask);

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
		break;
	case REQUESTER_SEND_DATA:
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
 * @detail	When using GCC, there is noting to do,
 * 			so when using GCC, you can not call periodically this function.
 * 			When using LLVM, new data is checked every CONSOLE_CFG_RPMSG_INTERVAL calls.
 */
void CONSOLE_Task(void)
{
	static uint32_t call_cnt = 0;

	bool oqueue_is_empty;

	struct OutputPackage *op = NULL;

	call_cnt++;
	if (call_cnt < CONSOLE_CFG_RPMSG_INTERVAL) {
		return;
	}
	call_cnt = 0;

	ioCriticalEnter(RPMSG_LOCK_OUTPUT);
	oqueue_is_empty = s_oqueue->head == s_oqueue->tail ? true : false;
	if (oqueue_is_empty) {
		op = &s_oqueue->packages[s_oqueue->tail];
		if (op->length) {
			s_oqueue->tail++;
			if (s_oqueue->tail >= CONSOLE_CFG_RPMSG_W_NUM) {
				s_oqueue->tail = 0;
			}
		}
	}
	ioCriticalExit(RPMSG_LOCK_OUTPUT);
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
			R_IPC_MessageSend(IPC_INSTANCE.p_ctrl, (uint32_t)s_oqueue);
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
		s_oqueue = (struct OutputQueue *)msg;
		s_requester.sm_connect = CONNECT_SM_VALID_OCACHE;
		R_IPC_MessageSend(IPC_INSTANCE.p_ctrl, IPC_MSG_VALID_OCACHE);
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
		break;
	case PRINTER_SEND_DATA:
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
 * 			Requester can only operate s_icache[0].
 */
void CONSOLE_Task(void)
{
	bool oqueue_not_empty;
	uint16_t i;
	uint32_t primask;

	struct OutputPackage *op = NULL;
	struct InputPackage *ip_current = NULL;
	struct InputPackage *ip_previous = NULL;

	if ((s_printer.status == PRINTER_RECEIVE_DATA) || (s_printer.status == PRINTER_UNCONNECT)) {
		return;
	}

	/* Handle output */
	ioCriticalEnter(RPMSG_LOCK_OUTPUT);
	oqueue_not_empty = s_oqueue.head != s_oqueue.tail ? true : false;
	ioCriticalExit(RPMSG_LOCK_OUTPUT);
#if CONSOLE_CFG_RPMSG_NO_BLOCK
	uint32_t j;
	uint32_t extra_num;
	uint32_t err;

	if (oqueue_not_empty) {
		op = &s_oqueue.packages[s_oqueue.head];
		if (op->sending) {
			if (op->send_finish) {
				IO_LOCK_TAKE(op);
				op->length = 0;
				op->sending = 0;
				op->send_finish = 0;
				IO_LOCK_GIVE(op);
				ioCriticalEnter(RPMSG_LOCK_OUTPUT);
				s_oqueue.head++;
				if (s_oqueue.head >= CONSOLE_CFG_RPMSG_W_NUM) {
					s_oqueue.head = 0;
				}
				ioCriticalExit(RPMSG_LOCK_OUTPUT);
			}
		}
		else {
			IO_LOCK_TAKE(op);
			extra_num = 0;
			if (s_output_buffer.length == 0) {
				s_output_buffer.buffer[0] = op->data[0];
			}
			else {
				if ((op->data[0] == '\n') && (s_output_buffer.buffer[s_output_buffer.length - 1] != '\r')) {
					s_output_buffer.buffer[0] = '\r';
					extra_num++;
				}
				s_output_buffer.buffer[extra_num] = op->data[0];
			}
			for (j = 1; j < op->length; j++) {
				if ((op->data[j] == '\n') && (op->data[j - 1] != '\r')) {
					s_output_buffer.buffer[j + extra_num] = '\r';
					extra_num++;
				}
				s_output_buffer.buffer[j + extra_num] = op->data[j];
			}
			s_output_buffer.length = op->length + extra_num;
			IO_LOCK_GIVE(op);
		#if SCI_B_UART_CFG_DTC_SUPPORTED
			uint32_t data_addr = (uint32_t)s_output_buffer.buffer;
			if ((data_addr >= 0x20000000) && (data_addr < 0x20010000)) {
				data_addr += 0x0A010000;
			}
			uint8_t *dtc_stcm = (uint8_t *)data_addr;
			err = R_SCI_B_UART_Write(CONSOLE_CFG_UART_INSTANCE.p_ctrl, dtc_stcm, s_output_buffer.length);
		#else
			err = R_SCI_B_UART_Write(CONSOLE_CFG_UART_INSTANCE.p_ctrl, (uint8_t const *)s_output_buffer.buffer, s_output_buffer.length);
		#endif
			if (err) {
				CONSOLE_LOGE("UART_Write failed: %" PRIu32, err);
			}
			else {
				op->sending = 1;
			}
		}
	}
#else
	while (oqueue_not_empty) {
		op = &s_oqueue.packages[s_oqueue.head];
		IO_LOCK_TAKE(op);
	#if defined(__ARMCOMPILER_VERSION)
		for (uint32_t u32i = 0; u32i < op->length; u32i++) {
			fputc(op->data[u32i], NULL);
		}
		op->length = 0;
		__DMB();
	#elif defined(__clang_version__)
		for (uint32_t u32i = 0; u32i < op->length; u32i++) {
			__fputc(op->data[u32i], NULL);
		}
		op->length = 0;
		__DMB();
	#else
		_write(1, op->data, op->length);
		op->length = 0;
		__DMB();
	#endif
		IO_LOCK_GIVE(op);

		ioCriticalEnter(RPMSG_LOCK_OUTPUT);
		s_oqueue.head++;
		if (s_oqueue.head >= CONSOLE_CFG_RPMSG_W_NUM) {
			s_oqueue.head = 0;
		}
		oqueue_not_empty = s_oqueue.head != s_oqueue.tail ? true : false;
		ioCriticalExit(RPMSG_LOCK_OUTPUT);
	}
#endif /* #if CONSOLE_CFG_RPMSG_NO_BLOCK */

	/* Handle input */
	for (i = 1; i < CONSOLE_CFG_RPMSG_R_NUM; i++) {
		ip_current = &s_icache[i];
		ip_previous = &s_icache[i - 1];
		if (ip_current->lock || ip_previous->lock) {
			break;
		}
		if ((ip_current->length == 0) || (ip_previous->length >= CONSOLE_CFG_RPMSG_R_SIZE)) {
			continue;
		}
		CONSOLE_LockTake(RPMSG_LOCK_INPUT, &primask);
		ioLock(ip_current, RPMSG_LOCK_INPUT);
		ioLock(ip_previous, RPMSG_LOCK_INPUT);
		CONSOLE_LockGive(RPMSG_LOCK_INPUT, &primask);
		copyToIP(ip_previous, ip_current);
		IO_LOCK_GIVE(ip_previous);
		IO_LOCK_GIVE(ip_current);
	}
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

static void copyToIP(struct InputPackage *ip_dest, struct InputPackage *ip_src)
{
	uint32_t avaliable_copy_length;

	uint32_t bytes_head_to_end = CONSOLE_CFG_RPMSG_R_SIZE - ip_src->head;
	uint32_t bytes_tail_to_end = CONSOLE_CFG_RPMSG_R_SIZE - ip_dest->tail;

	getAvaliableCopyLength(ip_dest, ip_src, &avaliable_copy_length);
	if (avaliable_copy_length < bytes_tail_to_end) {
		/* cavaliable_copy_length < bytes_tail_to_end < bytes_head_to_end
		 * avaliable_copy_length < bytes_head_to_end <= bytes_tail_to_end */
		if (avaliable_copy_length < bytes_head_to_end) {
			memcpy(&ip_dest->data[ip_dest->tail], &ip_src->data[ip_src->head], avaliable_copy_length);
			ip_src->head += avaliable_copy_length;
			ip_src->length -= avaliable_copy_length;
			IO_ASSERT_HEAD(ip_src);
			IO_ASSERT_LENGTH(ip_src);
			IO_RESET(ip_src);
			ip_dest->tail += avaliable_copy_length;
			ip_dest->length += avaliable_copy_length;
			IO_ASSERT_TAIL(ip_dest);
			IO_ASSERT_LENGTH(ip_dest);
		}
		/* case bytes_head_to_end <= avaliable_copy_length < bytes_tail_to_end */
		else {
			memcpy(&ip_dest->data[ip_dest->tail], &ip_src->data[ip_src->head], bytes_head_to_end);
			ip_src->head = 0;
			ip_src->length -= bytes_head_to_end;
			IO_ASSERT_LENGTH(ip_src);
			ip_dest->tail += bytes_head_to_end;
			ip_dest->length += bytes_head_to_end;
			IO_ASSERT_TAIL(ip_dest);
			getAvaliableCopyLength(ip_dest, ip_src, &avaliable_copy_length);
			if (avaliable_copy_length) {
				memcpy(&ip_dest->data[ip_dest->tail], ip_src->data, avaliable_copy_length);
				ip_src->head += avaliable_copy_length;
				ip_src->length -= avaliable_copy_length;
				IO_ASSERT_LENGTH(ip_src);
				ip_dest->tail += avaliable_copy_length;
				ip_dest->length += avaliable_copy_length;
				IO_ASSERT_LENGTH(ip_dest);
			}
			IO_RESET(ip_src);
		}
	}
	else {
		/* bytes_tail_to_end <= avaliable_copy_length < bytes_head_to_end */
		if (avaliable_copy_length < bytes_head_to_end) {
			memcpy(&ip_dest->data[ip_dest->tail], &ip_src->data[ip_src->head], bytes_tail_to_end);
			ip_src->head += bytes_tail_to_end;
			ip_src->length -= bytes_tail_to_end;
			IO_ASSERT_LENGTH(ip_src);
			ip_dest->tail = 0;
			ip_dest->length += bytes_tail_to_end;
			IO_ASSERT_LENGTH(ip_dest);
			getAvaliableCopyLength(ip_dest, ip_src, &avaliable_copy_length);
			if (avaliable_copy_length) {
				memcpy(ip_dest->data, &ip_src->data[ip_src->head], avaliable_copy_length);
				ip_src->head += avaliable_copy_length;
				ip_src->length -= avaliable_copy_length;
				IO_ASSERT_LENGTH(ip_src);
				ip_dest->tail += avaliable_copy_length;
				ip_dest->length += avaliable_copy_length;
				IO_ASSERT_LENGTH(ip_dest);
			}
			IO_RESET(ip_src);
		}
		else {
			/* bytes_tail_to_end < bytes_head_to_end <= avaliable_copy_length */
			if (bytes_tail_to_end < bytes_head_to_end) {
				memcpy(&ip_dest->data[ip_dest->tail], &ip_src->data[ip_src->head], bytes_tail_to_end);
				ip_src->head += bytes_tail_to_end;
				ip_src->length -= bytes_tail_to_end;
				IO_ASSERT_HEAD(ip_src);
				IO_ASSERT_LENGTH(ip_src);
				ip_dest->tail = 0;
				ip_dest->length += bytes_tail_to_end;
				IO_ASSERT_LENGTH(ip_dest);
				bytes_head_to_end -= bytes_tail_to_end;
				getAvaliableCopyLength(ip_dest, ip_src, &avaliable_copy_length);
				if (avaliable_copy_length) {
					memcpy(ip_dest->data, &ip_src->data[ip_src->head], bytes_head_to_end);
					ip_src->head = 0;
					ip_src->length -= bytes_head_to_end;
					IO_ASSERT_LENGTH(ip_src);
					ip_dest->tail += bytes_head_to_end;
					ip_dest->length += bytes_head_to_end;
					IO_ASSERT_LENGTH(ip_dest);
				}
				getAvaliableCopyLength(ip_dest, ip_src, &avaliable_copy_length);
				if (avaliable_copy_length) {
					memcpy(&ip_dest->data[ip_dest->tail], &ip_src->data[ip_src->head], avaliable_copy_length);
					ip_src->head += avaliable_copy_length;
					ip_src->length -= avaliable_copy_length;
					IO_ASSERT_LENGTH(ip_src);
					ip_dest->tail += avaliable_copy_length;
					ip_dest->length += avaliable_copy_length;
					IO_ASSERT_TAIL(ip_dest);
					IO_ASSERT_LENGTH(ip_dest);
				}
				IO_RESET(ip_src);
			}
			/* bytes_head_to_end <= bytes_tail_to_end <= avaliable_copy_length */
			else {
				memcpy(&ip_dest->data[ip_dest->tail], &ip_src->data[ip_src->head], bytes_head_to_end);
				ip_src->head = 0;
				ip_src->length -= bytes_head_to_end;
				IO_ASSERT_LENGTH(ip_src);
				ip_dest->tail += bytes_head_to_end;
				ip_dest->length += bytes_head_to_end;
				IO_ASSERT_TAIL(ip_dest);
				IO_ASSERT_LENGTH(ip_dest);
				bytes_tail_to_end -= bytes_head_to_end;
				getAvaliableCopyLength(ip_dest, ip_src, &avaliable_copy_length);
				if (avaliable_copy_length) {
					memcpy(&ip_dest->data[ip_dest->tail], ip_src->data, bytes_tail_to_end);
					ip_src->head += bytes_tail_to_end;
					ip_src->length -= bytes_tail_to_end;
					IO_ASSERT_LENGTH(ip_src);
					ip_dest->tail = 0;
					ip_dest->length += bytes_tail_to_end;
					IO_ASSERT_LENGTH(ip_dest);
				}
				getAvaliableCopyLength(ip_dest, ip_src, &avaliable_copy_length);
				if (avaliable_copy_length) {
					memcpy(&ip_dest->data[ip_dest->tail], &ip_src->data[ip_src->head], avaliable_copy_length);
					ip_src->head += avaliable_copy_length;
					ip_src->length -= avaliable_copy_length;
					IO_ASSERT_HEAD(ip_src);
					IO_ASSERT_LENGTH(ip_src);
					ip_dest->tail += avaliable_copy_length;
					ip_dest->length += avaliable_copy_length;
					IO_ASSERT_LENGTH(ip_dest);
				}
				IO_RESET(ip_src);
			}
		}
	}
}

static void getAvaliableCopyLength(struct InputPackage *ip_dest, struct InputPackage *ip_src, uint32_t *acl)
{
	uint32_t ip_free = CONSOLE_CFG_RPMSG_R_SIZE - ip_dest->length;
	*acl = ip_free < ip_src->length ? ip_free : ip_src->length;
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
			ocache_addr = (uint32_t)&s_oqueue;
			if ((ocache_addr >= 0x20000000) && (ocache_addr < 0x20010000)) {
				ocache_addr += TCM_OFFSET;
			}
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
		ocache_addr = (uint32_t)&s_oqueue;
		if ((ocache_addr >= 0x20000000) && (ocache_addr < 0x20010000)) {
			ocache_addr += TCM_OFFSET;
		}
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

#endif /* #if I_AM_PRINTER */

/* No matter printer or requester, both of them have these functions */
#if CONSOLE_CFG_USE_RPMSG

void CONSOLE_LockGive(CONSOLE_RPMSGLockEnum elock, void *param) __attribute__((weak));
void CONSOLE_LockGive(CONSOLE_RPMSGLockEnum elock, void *param)
{
	uint32_t primask = *(uint32_t *)param;

	(void)elock;

	__set_PRIMASK(primask);
}

void CONSOLE_LockTake(CONSOLE_RPMSGLockEnum elock, void *param) __attribute__((weak));
void CONSOLE_LockTake(CONSOLE_RPMSGLockEnum elock, void *param)
{
	uint32_t *primask = (uint32_t *)param;

	(void)elock;

	*primask = __get_PRIMASK();
	__disable_irq();
}

static void ioCriticalEnter(CONSOLE_RPMSGLockEnum elock)
{
	bool acquired = false;

	acquired = ioCriticalTryEnter(elock);
	while (acquired == false) {
		R_BSP_SoftwareDelay(10, BSP_DELAY_UNITS_MICROSECONDS);
		acquired = ioCriticalTryEnter(elock);
	}
}

static void ioCriticalExit(CONSOLE_RPMSGLockEnum elock)
{
	if (elock == RPMSG_LOCK_INPUT) {
		R_BSP_IpcSemaphoreGive(&sc_input_sem);
	}
	else {
		R_BSP_IpcSemaphoreGive(&sc_output_sem);
	}
}

static bool ioCriticalTryEnter(CONSOLE_RPMSGLockEnum elock)
{
	fsp_err_t err;

	if (elock == RPMSG_LOCK_INPUT) {
		err = R_BSP_IpcSemaphoreTake(&sc_input_sem);
	}
	else {
		err = R_BSP_IpcSemaphoreTake(&sc_output_sem);
	}

	return err == FSP_SUCCESS ? true : false;
}

static void ioLock(void *io, CONSOLE_RPMSGLockEnum elock)
{
	bool acquired;

	acquired = ioTryLock(io, elock);
	while (acquired == false) {
		R_BSP_SoftwareDelay(10, BSP_DELAY_UNITS_MICROSECONDS);
		acquired = ioTryLock(io, elock);
	}
}

static bool ioTryLock(void *io, CONSOLE_RPMSGLockEnum elock)
{
	fsp_err_t err;

	bool acquired = false;
	struct InputPackage *ip = NULL;
	struct OutputPackage *op = NULL;

	if (elock == RPMSG_LOCK_INPUT) {
		ip = (struct InputPackage *)io;
		err = R_BSP_IpcSemaphoreTake(&sc_input_sem);
		if (err == FSP_SUCCESS) {
			__DMB();
			if (ip->lock == 0) {
				ip->lock = 1;
				acquired = true;
			}
			__DMB();
			R_BSP_IpcSemaphoreGive(&sc_input_sem);
		}
	}
	else {
		op = (struct OutputPackage *)io;
		err = R_BSP_IpcSemaphoreTake(&sc_output_sem);
		if (err == FSP_SUCCESS) {
			__DMB();
			if (op->lock == 0) {
				op->lock = 1;
				acquired = true;
			}
			__DMB();
			R_BSP_IpcSemaphoreGive(&sc_output_sem);
		}
	}

	return acquired;
}

#endif
