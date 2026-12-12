/*
 * Smart desk lamp, STM32F103C8T6 on an 8 MHz crystal.
 *
 *   PA9  TIM1_CH2  lamp (Q2)          PA3  TIM2_CH4  passive buzzer (Q1)
 *   PA2  ADC1_IN2  light sensor       PB9  key K1    PB1  key K2
 *   PB8  OLED SCL  PB7  OLED SDA
 *   PB12 serial RX from SU-03T (B2)   PB13 serial TX to SU-03T (B3), 9600 8N1
 *
 * From the voice module:  EF cmd FE   (see the CMD_ values below)
 * To the voice module:    AA 55 01 55 AA  "40 minutes of reading are up"
 *
 * K1: off -> night -> read -> light -> auto -> off
 * K2: stop the reminder music (after 10 s); in read mode, test the reminder
 */
#include <stdint.h>
#include "font.h"

/* ------------- adjustable settings ------------- */
#define READ_LIMIT_MS   (40u * 60u * 1000u)   /* reading reminder */
#define TEST_LEAD_MS    5000u                 /* "test reminder" fires after this */
#define MUSIC_MIN_MS    10000u                /* music cannot be stopped earlier */
#define ANNOUNCE_MS     3000u                 /* let the module speak first */
#define AUTO_DIM_ADC    1900                  /* below: bright room, 30 % */
#define AUTO_DARK_ADC   2400                  /* above: dark room, 90 % */
#define AUTO_MARGIN     100                   /* hysteresis */
static const uint16_t level_duty[4] = { 0, 300, 600, 900 };   /* per mille */

/* ------------- registers ------------- */
#define REG(address) (*(volatile uint32_t *)(address))
#define RCC_CR      REG(0x40021000)
#define RCC_CFGR    REG(0x40021004)
#define RCC_APB2ENR REG(0x40021018)
#define RCC_APB1ENR REG(0x4002101C)
#define AFIO_EXTICR4 REG(0x40010014)
#define EXTI_IMR    REG(0x40010400)
#define EXTI_FTSR   REG(0x4001040C)
#define EXTI_PR     REG(0x40010414)
#define NVIC_ISER0  REG(0xE000E100)
#define NVIC_ISER1  REG(0xE000E104)
#define SYST_CSR    REG(0xE000E010)
#define SYST_RVR    REG(0xE000E014)
#define SYST_CVR    REG(0xE000E018)
#define DEMCR       REG(0xE000EDFC)
#define DWT_CTRL    REG(0xE0001000)
#define DWT_CYCCNT  REG(0xE0001004)

typedef struct { volatile uint32_t CRL, CRH, IDR, ODR, BSRR, BRR, LCKR; } gpio_t;
typedef struct {
    volatile uint32_t CR1, CR2, SMCR, DIER, SR, EGR, CCMR1, CCMR2, CCER, CNT,
                      PSC, ARR, RCR, CCR1, CCR2, CCR3, CCR4, BDTR;
} tim_t;
typedef struct {
    volatile uint32_t SR, CR1, CR2, SMPR1, SMPR2, JOFR[4], HTR, LTR,
                      SQR1, SQR2, SQR3, JSQR, JDR[4], DR;
} adc_t;

#define GPIOA ((gpio_t *)0x40010800)
#define GPIOB ((gpio_t *)0x40010C00)
#define TIM1  ((tim_t *)0x40012C00)
#define TIM2  ((tim_t *)0x40000000)
#define TIM3  ((tim_t *)0x40000400)
#define ADC1  ((adc_t *)0x40012400)

enum { ANALOG = 0x0, OUTPUT = 0x3, OPEN_DRAIN = 0x6, INPUT_PULL = 0x8, ALTERNATE = 0xB };
enum { MODE_OFF, MODE_NIGHT, MODE_READ, MODE_LIGHT, MODE_AUTO };
enum { BY_KEY, BY_VOICE };
enum { CMD_NIGHT = 1, CMD_READ, CMD_LIGHT, CMD_TEST, CMD_OFF, CMD_AUTO, CMD_STOP,
       CMD_SELFTEST = 100 };

/* Lives at 0x20000000 so the PC can read it over SWD (see tools/lamp.py). */
typedef struct {
    uint32_t magic, uptime_ms, crystal_ok, oled_address, mode, source, duty,
             adc, reading_ms, alarm, voice_frames, last_command, rx_bytes,
             tx_messages, key1_presses, key2_presses, selftest, command;
} status_t;

__attribute__((section(".status"))) volatile status_t status;

static volatile uint32_t ms;

void SysTick_Handler(void) { ms++; }

static void pin_mode(gpio_t *port, int pin, uint32_t mode)
{
    volatile uint32_t *cr = pin < 8 ? &port->CRL : &port->CRH;
    int shift = (pin % 8) * 4;
    *cr = (*cr & ~(0xFu << shift)) | (mode << shift);
}

/* ------------- software serial port ------------- */
#define BIT_TICKS (8000000u / 9600u)

static volatile uint32_t rx_line = 12;          /* 13 only during the self test */
static volatile uint8_t rx_shift, rx_count, rx_command;
static volatile uint8_t test_buffer[4], test_length;

static void rx_byte(uint8_t byte)
{
    static uint8_t state, value;

    status.rx_bytes++;
    if (rx_line != 12) {                        /* self test: just record */
        if (test_length < sizeof test_buffer) test_buffer[test_length++] = byte;
        return;
    }
    if (byte == 0xEF) {
        state = 1;
    } else if (state == 1) {
        value = byte;
        state = 2;
    } else {
        if (state == 2 && byte == 0xFE && value >= CMD_NIGHT && value <= CMD_STOP) {
            rx_command = value;
            status.voice_frames++;
        }
        state = 0;
    }
}

/* Start bit seen: hand the rest of the byte to TIM3. */
void EXTI15_10_IRQHandler(void)
{
    uint32_t bit = 1u << rx_line;
    if (!(EXTI_PR & EXTI_IMR & bit)) {
        EXTI_PR = EXTI_PR & 0xFC00;
        return;
    }
    EXTI_IMR &= ~bit;
    EXTI_PR = bit;
    rx_shift = 0;
    rx_count = 0;
    TIM3->ARR = BIT_TICKS + BIT_TICKS / 2 - 1;  /* middle of data bit 0 */
    TIM3->CNT = 0;
    TIM3->SR = 0;
    TIM3->CR1 = 1;
}

void TIM3_IRQHandler(void)
{
    TIM3->SR = 0;
    uint32_t level = (GPIOB->IDR >> rx_line) & 1u;
    if (rx_count < 8) {
        rx_shift |= (uint8_t)(level << rx_count);
        if (rx_count++ == 0) TIM3->ARR = BIT_TICKS - 1;
        return;
    }
    TIM3->CR1 = 0;
    if (level) rx_byte(rx_shift);               /* stop bit must be high */
    EXTI_PR = 1u << rx_line;
    EXTI_IMR |= 1u << rx_line;
}

static void uart_send(const uint8_t *data, int length)
{
    while (length--) {
        uint32_t frame = ((uint32_t)*data++ << 1) | 0x200;   /* start, 8 data, stop */
        uint32_t next = DWT_CYCCNT;
        for (int i = 0; i < 10; i++, frame >>= 1) {
            GPIOB->BSRR = (frame & 1) ? (1u << 13) : (1u << 29);
            next += BIT_TICKS;
            while ((int32_t)(DWT_CYCCNT - next) < 0) { }
        }
    }
}

/* Sends on PB13 and receives on the same pin, to prove both directions work. */
static void serial_selftest(void)
{
    static const uint8_t pattern[4] = { 0x55, 0xA5, 0x00, 0xFF };

    EXTI_IMR &= ~(1u << 12);
    TIM3->CR1 = 0;
    rx_line = 13;
    test_length = 0;
    AFIO_EXTICR4 = (AFIO_EXTICR4 & ~0x00F0u) | 0x0010u;
    EXTI_FTSR |= 1u << 13;
    EXTI_PR = 1u << 13;
    EXTI_IMR |= 1u << 13;

    uart_send(pattern, sizeof pattern);
    for (uint32_t start = ms; ms - start < 3; ) { }

    EXTI_IMR &= ~(1u << 13);
    TIM3->CR1 = 0;
    rx_line = 12;
    EXTI_PR = 1u << 12;
    EXTI_IMR |= 1u << 12;

    int good = test_length == sizeof pattern;
    for (unsigned i = 0; good && i < sizeof pattern; i++) good = test_buffer[i] == pattern[i];
    status.selftest = good ? 1 : 2;
}

/* ------------- buzzer and music ------------- */

static void buzzer(uint32_t frequency)          /* 0 = silent, Q1 off */
{
    if (frequency) {
        TIM2->ARR = 1000000u / frequency - 1;
        TIM2->CCR4 = 500000u / frequency;
    } else {
        TIM2->CCR4 = 0;
    }
    TIM2->EGR = 1;
}

/* "Twinkle Twinkle Little Star", about 19 seconds. */
static const uint16_t song[] = {
    523, 523, 784, 784, 880, 880, 784,   698, 698, 659, 659, 587, 587, 523,
    784, 784, 698, 698, 659, 659, 587,   784, 784, 698, 698, 659, 659, 587,
    523, 523, 784, 784, 880, 880, 784,   698, 698, 659, 659, 587, 587, 523,
};
#define SONG_LENGTH (sizeof song / sizeof song[0])
#define NOTE_MS(i)  (((i) % 7 == 6) ? 800u : 400u)

static uint32_t alarm_start, note_start, beep_start, beep_length;
static unsigned note;
static int stop_requested;

static void beep(uint32_t frequency, uint32_t length)
{
    if (status.alarm) return;
    buzzer(frequency);
    beep_start = ms;
    beep_length = length;
}

static void start_alarm(void)
{
    static const uint8_t announce[] = { 0xAA, 0x55, 0x01, 0x55, 0xAA };

    status.alarm = 1;
    stop_requested = 0;
    note = 0;
    note_start = 0;
    beep_length = 0;
    buzzer(0);
    uart_send(announce, sizeof announce);
    status.tx_messages++;
    alarm_start = ms;
}

static void end_alarm(void)
{
    status.alarm = 0;
    status.reading_ms = 0;                      /* next 40 minutes start now */
    buzzer(0);
}

static void run_sound(void)
{
    if (beep_length && ms - beep_start >= beep_length) {
        beep_length = 0;
        buzzer(0);
    }
    if (!status.alarm || ms - alarm_start < ANNOUNCE_MS) return;

    if (stop_requested && ms - alarm_start >= ANNOUNCE_MS + MUSIC_MIN_MS) {
        end_alarm();
    } else if (!note_start || ms - note_start >= NOTE_MS(note - 1)) {
        if (note == SONG_LENGTH) {
            end_alarm();
        } else {
            buzzer(song[note]);
            note++;
            note_start = ms;
        }
    } else if (ms - note_start >= NOTE_MS(note - 1) - 40) {
        buzzer(0);                              /* gap between notes */
    }
}

/* ------------- modes ------------- */

static uint32_t auto_level = 2;
static uint32_t light_filtered;

static uint32_t level_for(uint32_t adc)
{
    return adc < AUTO_DIM_ADC ? 1 : adc < AUTO_DARK_ADC ? 2 : 3;
}

static void set_mode(uint32_t mode, uint32_t source)
{
    if (mode != status.mode) {
        if (status.alarm) end_alarm();
        status.reading_ms = 0;                  /* reading must be continuous */
        if (mode == MODE_AUTO) auto_level = level_for(light_filtered);
    }
    status.mode = mode;
    status.source = source;
}

static void test_reminder(uint32_t source)
{
    if (status.alarm) return;
    set_mode(MODE_READ, source);
    status.reading_ms = READ_LIMIT_MS - TEST_LEAD_MS;
}

static void voice_command(uint32_t command)
{
    status.last_command = command;
    switch (command) {
    case CMD_NIGHT: set_mode(MODE_NIGHT, BY_VOICE); break;
    case CMD_READ:  set_mode(MODE_READ, BY_VOICE);  break;
    case CMD_LIGHT: set_mode(MODE_LIGHT, BY_VOICE); break;
    case CMD_TEST:  test_reminder(BY_VOICE);        break;
    case CMD_OFF:   set_mode(MODE_OFF, BY_VOICE);   break;
    case CMD_AUTO:  set_mode(MODE_AUTO, BY_VOICE);  break;
    case CMD_STOP:                              /* module answers "restarting the timer" */
        if (status.alarm) stop_requested = 1;   /* music still plays its minimum time */
        else status.reading_ms = 0;
        break;
    default: break;
    }
}

static void update_lamp(void)                   /* every 10 ms: smooth fade */
{
    int target = level_duty[status.mode == MODE_AUTO ? auto_level : status.mode];
    int duty = (int)status.duty;
    if (duty < target) duty = duty + 20 > target ? target : duty + 20;
    if (duty > target) duty = duty - 20 < target ? target : duty - 20;
    status.duty = (uint32_t)duty;
    TIM1->CCR2 = (uint32_t)duty;
}

static void update_auto(void)                   /* every 500 ms */
{
    uint32_t adc = light_filtered;
    if (auto_level == 1 && adc > AUTO_DIM_ADC + AUTO_MARGIN) auto_level = 2;
    else if (auto_level == 2 && adc > AUTO_DARK_ADC + AUTO_MARGIN) auto_level = 3;
    else if (auto_level == 2 && adc < AUTO_DIM_ADC - AUTO_MARGIN) auto_level = 1;
    else if (auto_level == 3 && adc < AUTO_DARK_ADC - AUTO_MARGIN) auto_level = 2;
}

/* ------------- OLED (SSD1306, bit-banged I2C) ------------- */

#define SCL(level) (GPIOB->BSRR = (level) ? (1u << 8) : (1u << 24))
#define SDA(level) (GPIOB->BSRR = (level) ? (1u << 7) : (1u << 23))

static void i2c_delay(void) { for (volatile int i = 0; i < 2; i++) { } }
static void i2c_start(void) { SDA(1); SCL(1); i2c_delay(); SDA(0); i2c_delay(); SCL(0); }
static void i2c_stop(void)  { SDA(0); i2c_delay(); SCL(1); i2c_delay(); SDA(1); i2c_delay(); }

static int i2c_write(uint8_t byte)
{
    for (int i = 0; i < 8; i++, byte <<= 1) {
        SDA(byte & 0x80); i2c_delay(); SCL(1); i2c_delay(); SCL(0);
    }
    SDA(1); i2c_delay(); SCL(1); i2c_delay();
    int acknowledged = !(GPIOB->IDR & (1u << 7));
    SCL(0);
    return acknowledged;
}

static void oled_command(uint8_t command)
{
    i2c_start();
    i2c_write(status.oled_address); i2c_write(0x00); i2c_write(command);
    i2c_stop();
}

/* Draw one 16-pixel row of UTF-8 text (row 0..3). */
static void oled_row(int row, const char *text)
{
    if (!status.oled_address) return;
    for (int half = 0; half < 2; half++) {
        const uint8_t *p = (const uint8_t *)text;
        int column = 0;

        oled_command(0xB0 | (row * 2 + half)); oled_command(0x00); oled_command(0x10);
        i2c_start();
        i2c_write(status.oled_address); i2c_write(0x40);
        while (*p) {
            const uint8_t *glyph = 0;
            int width = 8;
            if (*p < 0x80) {
                for (unsigned i = 0; ascii_chars[i]; i++)
                    if (ascii_chars[i] == (char)*p) glyph = ascii_glyphs[i];
                p++;
            } else {
                uint16_t code = (uint16_t)(((p[0] & 0x0F) << 12) | ((p[1] & 0x3F) << 6) | (p[2] & 0x3F));
                for (unsigned i = 0; i < sizeof wide_glyphs / sizeof wide_glyphs[0]; i++)
                    if (wide_glyphs[i].code == code) glyph = wide_glyphs[i].bits;
                width = 16;
                p += 3;
            }
            if (column + width > 128) break;
            for (int i = 0; i < width; i++) i2c_write(glyph ? glyph[half * width + i] : 0);
            column += width;
        }
        for (; column < 128; column++) i2c_write(0);
        i2c_stop();
    }
}

static void oled_init(void)
{
    static const uint8_t setup[] = {
        0xAE, 0xD5, 0x80, 0xA8, 0x3F, 0xD3, 0x00, 0x40, 0x8D, 0x14, 0x20, 0x02,
        0xA1, 0xC8, 0xDA, 0x12, 0x81, 0xCF, 0xD9, 0xF1, 0xDB, 0x40, 0xA4, 0xA6, 0xAF,
    };
    i2c_start();
    if (i2c_write(0x78)) status.oled_address = 0x78;
    i2c_stop();
    if (!status.oled_address) return;
    for (unsigned i = 0; i < sizeof setup; i++) oled_command(setup[i]);
}

static char *append(char *out, const char *text)
{
    while (*text) *out++ = *text++;
    *out = 0;
    return out;
}

static char *append_number(char *out, uint32_t value, int digits)
{
    char buffer[10];
    int count = 0;
    do { buffer[count++] = (char)('0' + value % 10); value /= 10; } while (value || count < digits);
    while (count) *out++ = buffer[--count];
    *out = 0;
    return out;
}

static void show_row(int row)
{
    static const char *const names[4] = { "关灯", "小夜灯", "阅读灯", "照明灯" };
    char line[48];

    switch (row) {
    case 0:
        if (status.mode == MODE_AUTO) {
            append(append_number(append(line, "模式:自动"), level_duty[auto_level] / 10, 1), "%");
        } else {
            append(append(line, "模式:"), names[status.mode]);
        }
        break;
    case 1:
        append(append(line, "控制模式:"),
               status.mode == MODE_AUTO ? "自动" : status.source == BY_VOICE ? "语音" : "手动");
        break;
    case 2:
        append(append_number(append(line, "光强:"), (4095 - light_filtered) * 100 / 4095, 1), "%");
        break;
    default:
        if (status.alarm) {
            append(line, "请休息一下!");
        } else {
            uint32_t seconds = status.reading_ms / 1000;
            char *end = append_number(append(line, "阅读计时:"), seconds / 60, 2);
            append_number(append(end, ":"), seconds % 60, 2);
        }
        break;
    }
    oled_row(row, line);
}

/* ------------- setup and main loop ------------- */

static void clock_init(void)
{
    RCC_CR |= 1u << 16;                                   /* crystal on */
    for (uint32_t i = 0; i < 200000; i++) {
        if (RCC_CR & (1u << 17)) {
            RCC_CFGR = (RCC_CFGR & ~3u) | 1u;             /* run from it */
            while ((RCC_CFGR & 0xCu) != 0x4u) { }
            status.crystal_ok = 1;
            return;
        }
    }                                                     /* else stay on 8 MHz RC */
}

static void hardware_init(void)
{
    clock_init();
    SYST_RVR = 8000 - 1;
    SYST_CVR = 0;
    SYST_CSR = 7;
    DEMCR |= 1u << 24;                                    /* cycle counter */
    DWT_CTRL |= 1u;

    /* AFIO, GPIOA, GPIOB, ADC1, TIM1 */
    RCC_APB2ENR |= (1u << 0) | (1u << 2) | (1u << 3) | (1u << 9) | (1u << 11);
    RCC_APB1ENR |= (1u << 0) | (1u << 1);                 /* TIM2, TIM3 */

    TIM1->PSC = 7;                                        /* 1 kHz PWM */
    TIM1->ARR = 999;
    TIM1->CCR2 = 0;
    TIM1->CCMR1 = (6u << 12) | (1u << 11);
    TIM1->CCER = 1u << 4;
    TIM1->BDTR = 1u << 15;
    TIM1->EGR = 1;
    TIM1->CR1 = (1u << 7) | 1u;
    pin_mode(GPIOA, 9, ALTERNATE);

    TIM2->PSC = 7;
    TIM2->ARR = 999;
    TIM2->CCR4 = 0;
    TIM2->CCMR2 = (6u << 12) | (1u << 11);
    TIM2->CCER = 1u << 12;
    TIM2->EGR = 1;
    TIM2->CR1 = (1u << 7) | 1u;
    pin_mode(GPIOA, 3, ALTERNATE);

    pin_mode(GPIOA, 2, ANALOG);
    ADC1->SMPR2 = 7u << 6;
    ADC1->SQR3 = 2;
    ADC1->CR2 = 1;
    for (uint32_t start = ms; ms - start < 2; ) { }
    ADC1->CR2 |= 1u << 3; while (ADC1->CR2 & (1u << 3)) { }
    ADC1->CR2 |= 1u << 2; while (ADC1->CR2 & (1u << 2)) { }
    ADC1->CR2 = (7u << 17) | (1u << 20) | 1u;

    /* TX idles high; keys, RX and OLED lines pulled or released high */
    GPIOB->BSRR = (1u << 13) | (1u << 12) | (1u << 9) | (1u << 1) | (1u << 8) | (1u << 7);
    pin_mode(GPIOB, 13, OUTPUT);
    pin_mode(GPIOB, 12, INPUT_PULL);
    pin_mode(GPIOB, 9, INPUT_PULL);
    pin_mode(GPIOB, 1, INPUT_PULL);
    pin_mode(GPIOB, 8, OPEN_DRAIN);
    pin_mode(GPIOB, 7, OPEN_DRAIN);

    TIM3->PSC = 0;
    TIM3->DIER = 1;
    AFIO_EXTICR4 = (AFIO_EXTICR4 & ~0x000Fu) | 0x0001u;   /* line 12 = port B */
    EXTI_FTSR |= 1u << 12;
    EXTI_PR = 1u << 12;
    EXTI_IMR |= 1u << 12;
    NVIC_ISER0 = 1u << 29;                                /* TIM3 */
    NVIC_ISER1 = 1u << (40 - 32);                         /* EXTI15_10 */
}

static uint32_t read_adc(void)
{
    ADC1->CR2 |= 1u << 22;
    while (!(ADC1->SR & (1u << 1))) { }
    return ADC1->DR;
}

/* Returns 1 once when a key settles into the pressed (low) state. */
static int key_pressed(int pin, uint8_t *history, uint8_t *down)
{
    *history = (uint8_t)((*history << 1) | !(GPIOB->IDR & (1u << pin)));
    if ((*history & 7) == 7 && !*down) { *down = 1; return 1; }
    if ((*history & 7) == 0) *down = 0;
    return 0;
}

int main(void)
{
    for (unsigned i = 0; i < sizeof status / 4; i++) ((volatile uint32_t *)&status)[i] = 0;
    status.magic = 0x504D414C;                            /* "LAMP" */

    hardware_init();
    for (uint32_t start = ms; ms - start < 100; ) { }
    oled_init();
    light_filtered = read_adc();

    uint8_t history1 = 0, history2 = 0, down1 = 0, down2 = 0;
    uint32_t last_tick = ms, last_row = ms, last_auto = ms, last_time = ms;
    int row = 0;

    for (;;) {
        uint32_t now = ms;
        status.uptime_ms = now;

        if (status.mode == MODE_READ && !status.alarm) {
            status.reading_ms += now - last_time;
            if (status.reading_ms >= READ_LIMIT_MS) {
                status.reading_ms = READ_LIMIT_MS;
                start_alarm();
            }
        }
        last_time = now;

        if (rx_command) {
            uint32_t command = rx_command;
            rx_command = 0;
            voice_command(command);
        }
        if (status.command) {                             /* injected by the PC */
            uint32_t command = status.command;
            status.command = 0;
            if (command == CMD_SELFTEST) serial_selftest();
            else voice_command(command);
        }

        run_sound();

        if (now - last_tick >= 10) {
            last_tick = now;
            status.adc = read_adc();
            light_filtered = (light_filtered * 15 + status.adc) / 16;
            update_lamp();

            if (key_pressed(9, &history1, &down1)) {
                status.key1_presses++;
                set_mode((status.mode + 1) % 5, BY_KEY);
                beep(2000, 40);
            }
            if (key_pressed(1, &history2, &down2)) {
                status.key2_presses++;
                if (status.alarm) stop_requested = 1;
                else if (status.mode == MODE_READ) test_reminder(BY_KEY);
            }
        }

        if (now - last_auto >= 500) {
            last_auto = now;
            update_auto();
        }

        if (now - last_row >= 100) {                      /* one row at a time */
            last_row = now;
            show_row(row);
            row = (row + 1) % 4;
        }
    }
}
