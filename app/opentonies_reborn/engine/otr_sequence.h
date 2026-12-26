// Exact ISO15693 (NFC-V) signal output.
// Copy of lib/digital_signal/digital_sequence.c from Momentum firmware (GPL-3.0) with exact
// rounding: the original drifts by up to 1.2 us on long answers.
#pragma once
#include <furi.h>
#include <furi_hal_gpio.h>
#include <furi_hal_nfc.h>
#include <furi_hal_resources.h>
#include <furi_hal_bus.h>
#include <stm32wbxx_ll_dma.h>
#include <stm32wbxx_ll_tim.h>

#define P_T  3125 // one 64 MHz tick in units of 5 ps
#define P_T2 (P_T / 2)
typedef struct {
    bool start_level;
    uint32_t size;
    int32_t remainder;
    uint32_t data[66];
} PSignal;
typedef struct PSeq PSeq;


/* Special value used to indicate the end of DMA ring buffer. */
#define DIGITAL_SEQUENCE_TIMER_MAX 0xFFFFFFFFUL

/* Time to wait in loops before returning */
#define DIGITAL_SEQUENCE_LOCK_WAIT_MS    10UL
#define DIGITAL_SEQUENCE_LOCK_WAIT_TICKS (DIGITAL_SEQUENCE_LOCK_WAIT_MS * 1000 * 64)

#define DIGITAL_SEQUENCE_GPIO_BUFFER_SIZE 2

/* Maximum capacity of the DMA ring buffer. */
#define DIGITAL_SEQUENCE_RING_BUFFER_SIZE 128

#define DIGITAL_SEQUENCE_RING_BUFFER_MIN_FREE_SIZE 2

/* Maximum amount of registered signals. */
#define DIGITAL_SEQUENCE_BANK_SIZE 32

typedef enum {
    PSeqStateIdle,
    PSeqStateActive,
} PSeqState;

typedef struct {
    uint32_t data[DIGITAL_SEQUENCE_RING_BUFFER_SIZE];
    uint32_t write_pos;
    uint32_t read_pos;
} PSeqRingBuffer;

typedef uint32_t PSeqGpioBuffer[DIGITAL_SEQUENCE_GPIO_BUFFER_SIZE];

typedef const PSignal* PSeqSignalBank[DIGITAL_SEQUENCE_BANK_SIZE];

struct PSeq {
    const GpioPin* gpio;

    uint32_t size;
    uint32_t max_size;

    LL_DMA_InitTypeDef dma_config_gpio;
    LL_DMA_InitTypeDef dma_config_timer;

    PSeqGpioBuffer gpio_buf;
    PSeqRingBuffer timer_buf;
    PSeqSignalBank signals;
    PSeqState state;

    uint8_t data[];
};

static PSeq* pseq_alloc(uint32_t size, const GpioPin* gpio) {
    furi_assert(size);
    furi_assert(gpio);

    PSeq* sequence = malloc(sizeof(PSeq) + size);

    sequence->gpio = gpio;
    sequence->max_size = size;

    sequence->dma_config_gpio.PeriphOrM2MSrcAddress = (uint32_t)&gpio->port->BSRR;
    sequence->dma_config_gpio.MemoryOrM2MDstAddress = (uint32_t)sequence->gpio_buf;
    sequence->dma_config_gpio.Direction = LL_DMA_DIRECTION_MEMORY_TO_PERIPH;
    sequence->dma_config_gpio.Mode = LL_DMA_MODE_CIRCULAR;
    sequence->dma_config_gpio.PeriphOrM2MSrcIncMode = LL_DMA_PERIPH_NOINCREMENT;
    sequence->dma_config_gpio.MemoryOrM2MDstIncMode = LL_DMA_MEMORY_INCREMENT;
    sequence->dma_config_gpio.PeriphOrM2MSrcDataSize = LL_DMA_PDATAALIGN_WORD;
    sequence->dma_config_gpio.MemoryOrM2MDstDataSize = LL_DMA_MDATAALIGN_WORD;
    sequence->dma_config_gpio.NbData = DIGITAL_SEQUENCE_GPIO_BUFFER_SIZE;
    sequence->dma_config_gpio.PeriphRequest = LL_DMAMUX_REQ_TIM2_UP;
    sequence->dma_config_gpio.Priority = LL_DMA_PRIORITY_VERYHIGH;

    sequence->dma_config_timer.PeriphOrM2MSrcAddress = (uint32_t)&TIM2->ARR;
    sequence->dma_config_timer.MemoryOrM2MDstAddress = (uint32_t)sequence->timer_buf.data;
    sequence->dma_config_timer.Direction = LL_DMA_DIRECTION_MEMORY_TO_PERIPH;
    sequence->dma_config_timer.Mode = LL_DMA_MODE_CIRCULAR;
    sequence->dma_config_timer.PeriphOrM2MSrcIncMode = LL_DMA_PERIPH_NOINCREMENT;
    sequence->dma_config_timer.MemoryOrM2MDstIncMode = LL_DMA_MEMORY_INCREMENT;
    sequence->dma_config_timer.PeriphOrM2MSrcDataSize = LL_DMA_PDATAALIGN_WORD;
    sequence->dma_config_timer.MemoryOrM2MDstDataSize = LL_DMA_MDATAALIGN_WORD;
    sequence->dma_config_timer.NbData = DIGITAL_SEQUENCE_RING_BUFFER_SIZE;
    sequence->dma_config_timer.PeriphRequest = LL_DMAMUX_REQ_TIM2_UP;
    sequence->dma_config_timer.Priority = LL_DMA_PRIORITY_HIGH;

    return sequence;
}

static void pseq_free(PSeq* sequence) {
    furi_assert(sequence);

    free(sequence);
}

static void pseq_register_signal(
    PSeq* sequence,
    uint8_t signal_index,
    const PSignal* signal) {
    furi_check(sequence);
    furi_check(signal);
    furi_check(signal_index < DIGITAL_SEQUENCE_BANK_SIZE);

    sequence->signals[signal_index] = signal;
}

static void pseq_add_signal(PSeq* sequence, uint8_t signal_index) {
    furi_check(sequence);
    furi_check(signal_index < DIGITAL_SEQUENCE_BANK_SIZE);
    furi_check(sequence->size < sequence->max_size);

    sequence->data[sequence->size++] = signal_index;
}

static inline void pseq_start_dma(PSeq* sequence) {
    furi_assert(sequence);

    LL_DMA_Init(DMA1, LL_DMA_CHANNEL_1, &sequence->dma_config_gpio);
    LL_DMA_Init(DMA1, LL_DMA_CHANNEL_2, &sequence->dma_config_timer);

    LL_DMA_EnableChannel(DMA1, LL_DMA_CHANNEL_1);
    LL_DMA_EnableChannel(DMA1, LL_DMA_CHANNEL_2);
}

static inline void pseq_stop_dma(void) {
    LL_DMA_DisableChannel(DMA1, LL_DMA_CHANNEL_1);
    LL_DMA_DisableChannel(DMA1, LL_DMA_CHANNEL_2);
    LL_DMA_ClearFlag_TC1(DMA1);
    LL_DMA_ClearFlag_TC2(DMA1);
}

static inline void pseq_start_timer(void) {
    furi_hal_bus_enable(FuriHalBusTIM2);

    LL_TIM_SetCounterMode(TIM2, LL_TIM_COUNTERMODE_UP);
    LL_TIM_SetClockDivision(TIM2, LL_TIM_CLOCKDIVISION_DIV1);
    LL_TIM_SetPrescaler(TIM2, 0);
    LL_TIM_SetAutoReload(TIM2, DIGITAL_SEQUENCE_TIMER_MAX);
    LL_TIM_SetCounter(TIM2, 0);

    LL_TIM_EnableCounter(TIM2);
    LL_TIM_EnableUpdateEvent(TIM2);
    LL_TIM_EnableDMAReq_UPDATE(TIM2);
    LL_TIM_GenerateEvent_UPDATE(TIM2);
}

static void pseq_stop_timer(void) {
    LL_TIM_DisableCounter(TIM2);
    LL_TIM_DisableUpdateEvent(TIM2);
    LL_TIM_DisableDMAReq_UPDATE(TIM2);

    furi_hal_bus_disable(FuriHalBusTIM2);
}

static inline void pseq_init_gpio_buffer(
    PSeq* sequence,
    const PSignal* first_signal) {
    const uint32_t bit_set = sequence->gpio->pin << GPIO_BSRR_BS0_Pos
        ;

    const uint32_t bit_reset = sequence->gpio->pin << GPIO_BSRR_BR0_Pos
        ;

    if(first_signal->start_level) {
        sequence->gpio_buf[0] = bit_set;
        sequence->gpio_buf[1] = bit_reset;
    } else {
        sequence->gpio_buf[0] = bit_reset;
        sequence->gpio_buf[1] = bit_set;
    }
}

__attribute__((optimize("O2"))) static inline void pseq_finish(PSeq* sequence) {
    if(sequence->state == PSeqStateActive) {
        const uint32_t prev_timer = DWT->CYCCNT;

        do {
            /* Special value has been loaded into the timer, signaling the end of transmission. */
            if(TIM2->ARR == DIGITAL_SEQUENCE_TIMER_MAX) {
                break;
            }

            if(DWT->CYCCNT - prev_timer > DIGITAL_SEQUENCE_LOCK_WAIT_TICKS) {
                PSeqRingBuffer* dma_buffer = &sequence->timer_buf;
                dma_buffer->read_pos = DIGITAL_SEQUENCE_RING_BUFFER_SIZE -
                                       LL_DMA_GetDataLength(DMA1, LL_DMA_CHANNEL_2);
                FURI_LOG_D(
                    "OtrSeq",
                    "[SEQ] hung %lu ms in finish (ARR 0x%08lx, read %lu, write %lu)",
                    DIGITAL_SEQUENCE_LOCK_WAIT_MS,
                    TIM2->ARR,
                    dma_buffer->read_pos,
                    dma_buffer->write_pos);
                break;
            }
        } while(true);
    }

    pseq_stop_timer();
    pseq_stop_dma();
}

static inline void pseq_enqueue_period(PSeq* sequence, uint32_t length) {
    PSeqRingBuffer* dma_buffer = &sequence->timer_buf;

    if(sequence->state == PSeqStateActive) {
        const uint32_t prev_timer = DWT->CYCCNT;

        do {
            dma_buffer->read_pos =
                DIGITAL_SEQUENCE_RING_BUFFER_SIZE - LL_DMA_GetDataLength(DMA1, LL_DMA_CHANNEL_2);

            const uint32_t size_free = (DIGITAL_SEQUENCE_RING_BUFFER_SIZE + dma_buffer->read_pos -
                                        dma_buffer->write_pos) %
                                       DIGITAL_SEQUENCE_RING_BUFFER_SIZE;

            if(size_free > DIGITAL_SEQUENCE_RING_BUFFER_MIN_FREE_SIZE) {
                break;
            }

            if(DWT->CYCCNT - prev_timer > DIGITAL_SEQUENCE_LOCK_WAIT_TICKS) {
                FURI_LOG_D(
                    "OtrSeq",
                    "[SEQ] hung %lu ms in queue (ARR 0x%08lx, read %lu, write %lu)",
                    DIGITAL_SEQUENCE_LOCK_WAIT_MS,
                    TIM2->ARR,
                    dma_buffer->read_pos,
                    dma_buffer->write_pos);
                break;
            }

            if(TIM2->ARR == DIGITAL_SEQUENCE_TIMER_MAX) {
                FURI_LOG_D(
                    "OtrSeq",
                    "[SEQ] buffer underrun in queue (ARR 0x%08lx, read %lu, write %lu)",
                    TIM2->ARR,
                    dma_buffer->read_pos,
                    dma_buffer->write_pos);
                break;
            }
        } while(true);
    }

    dma_buffer->data[dma_buffer->write_pos] = length;

    dma_buffer->write_pos += 1;
    dma_buffer->write_pos %= DIGITAL_SEQUENCE_RING_BUFFER_SIZE;

    dma_buffer->data[dma_buffer->write_pos] = DIGITAL_SEQUENCE_TIMER_MAX;
}

static inline void pseq_timer_buffer_reset(PSeq* sequence) {
    sequence->timer_buf.data[0] = DIGITAL_SEQUENCE_TIMER_MAX;
    sequence->timer_buf.read_pos = 0;
    sequence->timer_buf.write_pos = 0;
}

__attribute__((optimize("O2"))) static void pseq_transmit(PSeq* sequence) {
    furi_check(sequence);
    furi_check(sequence->size);
    furi_check(sequence->state == PSeqStateIdle);

    FURI_CRITICAL_ENTER();

    furi_hal_gpio_init(sequence->gpio, GpioModeOutputPushPull, GpioPullNo, GpioSpeedVeryHigh);

    const PSignal* signal_current = sequence->signals[sequence->data[0]];

    pseq_init_gpio_buffer(sequence, signal_current);

    int32_t remainder_ticks = 0;
    uint32_t reload_value_carry = 0;
    uint32_t next_signal_index = 1;

    for(;;) {
        const PSignal* signal_next =
            (next_signal_index < sequence->size) ?
                sequence->signals[sequence->data[next_signal_index++]] :
                NULL;

        for(uint32_t i = 0; i < signal_current->size; i++) {
            const bool is_last_value = (i == signal_current->size - 1);
            const uint32_t reload_value = signal_current->data[i] + reload_value_carry;

            reload_value_carry = 0;

            if(is_last_value) {
                if(signal_next != NULL) {
                    /* Special case: signal boundary. Depending on whether the adjacent levels are equal or not,
                     * they will be combined to a single one or handled separately. */
                    const bool end_level = signal_current->start_level ^
                                           ((signal_current->size % 2) == 0);

                    /* If the adjacent levels are equal, carry the current period duration over to the next signal. */
                    if(end_level == signal_next->start_level) {
                        reload_value_carry = reload_value + 1; // both parts lose one tick in ARR
                    }
                } else {
                    /** Special case: during the last period of the last signal, hold the output level indefinitely.
                     * @see digital_signal.h
                     *
                     * Setting reload_value_carry to a non-zero value will prevent the respective period from being
                     * added to the DMA ring buffer. */
                    reload_value_carry = 1;
                }
            }

            /* A non-zero reload_value_carry means that the level was the same on the both sides of the signal boundary
             * and the two respective periods were combined to one. */
            if(reload_value_carry == 0) {
                pseq_enqueue_period(sequence, reload_value);
            }

            if(sequence->state == PSeqStateIdle) {
                const bool is_buffer_filled = sequence->timer_buf.write_pos >=
                                              (DIGITAL_SEQUENCE_RING_BUFFER_SIZE -
                                               DIGITAL_SEQUENCE_RING_BUFFER_MIN_FREE_SIZE);
                const bool is_end_of_data = (signal_next == NULL) && is_last_value;

                if(is_buffer_filled || is_end_of_data) {
                    pseq_start_dma(sequence);
                    pseq_start_timer();
                    sequence->state = PSeqStateActive;
                }
            }
        }

        /* Exit the loop here when no further signals are available */
        if(signal_next == NULL) break;

        /* Prevent the rounding error from accumulating by distributing it across multiple periods. */
        remainder_ticks += signal_current->remainder;
        if(remainder_ticks >= P_T2) {
            remainder_ticks -= P_T;
            reload_value_carry += 1;
        } else if(remainder_ticks < -P_T2) {
            remainder_ticks += P_T;
            reload_value_carry -= 1; // may wrap: it is added back modulo 2^32
        }

        signal_current = signal_next;
    };

    pseq_finish(sequence);
    pseq_timer_buffer_reset(sequence);

    FURI_CRITICAL_EXIT();

    sequence->state = PSeqStateIdle;
}

static void pseq_clear(PSeq* sequence) {
    furi_assert(sequence);

    sequence->size = 0;
}

static void psig_add(PSignal* s, uint32_t fc, bool level) {
    int32_t t = (int32_t)(((uint64_t)fc * 200000000000ULL + 6780000ULL) / 13560000ULL) + s->remainder;
    const bool merge = s->size && ((s->start_level ^ !(s->size % 2)) == level);
    if(!s->size) s->start_level = level;
    if(merge) t += (int32_t)(s->data[s->size - 1] + 1) * P_T;
    int32_t v = t / P_T, rest = t - v * P_T;
    if(rest > P_T2) {
        v++;
        rest -= P_T;
    }
    if(!merge) s->size++;
    s->data[s->size - 1] = (uint32_t)v - 1;
    s->remainder = rest;
}
static void psig_sub(PSignal* s, int n) {
    for(int i = 0; i < 16 * n; i++) psig_add(s, 16, !(i % 2));
}
enum { PSof, PEof, POne, PZero, PNum };
typedef struct {
    PSignal sig[PNum];
    PSeq* seq;
} OtrTx;
static OtrTx* otr_tx_alloc(void) {
    OtrTx* t = malloc(sizeof(OtrTx));
    memset(t, 0, sizeof(OtrTx));
    psig_sub(&t->sig[PSof], 3);
    psig_add(&t->sig[PSof], 256, false);
    psig_sub(&t->sig[PSof], 1);
    psig_sub(&t->sig[PEof], 1);
    psig_add(&t->sig[PEof], 256, false);
    psig_sub(&t->sig[PEof], 3);
    psig_add(&t->sig[POne], 256, false);
    psig_sub(&t->sig[POne], 1);
    psig_sub(&t->sig[PZero], 1);
    psig_add(&t->sig[PZero], 256, false);
    t->seq = pseq_alloc(64 * 8 + 2, &gpio_spi_r_mosi);
    for(int i = 0; i < PNum; i++) pseq_register_signal(t->seq, i, &t->sig[i]);
    return t;
}
static void otr_tx_free(OtrTx* t) {
    pseq_free(t->seq);
    free(t);
}
static void otr_tx_send(OtrTx* t, const uint8_t* d, size_t n) {
    FURI_CRITICAL_ENTER();
    pseq_clear(t->seq);
    pseq_add_signal(t->seq, PSof);
    for(size_t i = 0; i < n * 8; i++)
        pseq_add_signal(t->seq, (d[i / 8] >> (i % 8)) & 1 ? POne : PZero);
    pseq_add_signal(t->seq, PEof);
    pseq_transmit(t->seq);
    FURI_CRITICAL_EXIT();
}
