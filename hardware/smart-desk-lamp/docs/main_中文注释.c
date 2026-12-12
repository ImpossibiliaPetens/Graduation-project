/* 智能台灯控制程序  主控：STM32F103C8T6（8MHz 晶振） */
/* PA9  台灯调光(Q2)        PA3  无源蜂鸣器(Q1) */
/* PA2  光敏电阻            PB9  按键K1(SW2)    PB1  按键K2(SW3) */
/* PB8  OLED时钟SCL         PB7  OLED数据SDA */
/* PB12 串口接收(语音模块B2)  PB13 串口发送(语音模块B3)  9600 8N1 */
#include <stdint.h>
#include "font.h"

/* 可调参数：提醒时间、音乐时长、自动调光阈值、三档亮度 */
#define READ_LIMIT_MS   (40u * 60u * 1000u)     /* 阅读提醒时间：40分钟 */
#define TEST_LEAD_MS    5000u                   /* 测试提醒延时：5秒 */
#define MUSIC_MIN_MS    10000u                  /* 音乐最短播放：10秒 */
#define ANNOUNCE_MS     3000u                   /* 先留3秒给语音播报 */
#define AUTO_DIM_ADC    1900                    /* 小于此值：环境亮，30% */
#define AUTO_DARK_ADC   2400                    /* 大于此值：环境暗，90% */
#define AUTO_MARGIN     100                     /* 缓冲区大小 */
static const uint16_t level_duty[4] = { 0, 300, 600, 900 };  /* 亮度(千分比)：关/夜灯/阅读/照明 */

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

/* 工作模式、控制来源、语音指令编号 */
enum { ANALOG = 0x0, OUTPUT = 0x3, OPEN_DRAIN = 0x6, INPUT_PULL = 0x8, ALTERNATE = 0xB };
enum { MODE_OFF, MODE_NIGHT, MODE_READ, MODE_LIGHT, MODE_AUTO };  /* 关灯/小夜灯/阅读/照明/自动 */
enum { BY_KEY, BY_VOICE };                      /* 按键控制/语音控制 */
/* 与语音模块发送的指令号一致 */
enum { CMD_NIGHT = 1, CMD_READ, CMD_LIGHT, CMD_TEST, CMD_OFF, CMD_AUTO, CMD_STOP,
       CMD_SELFTEST = 100 };

typedef struct {
    uint32_t magic, uptime_ms, crystal_ok, oled_address, mode, source, duty,
             adc, reading_ms, alarm, voice_frames, last_command, rx_bytes,
             tx_messages, key1_presses, key2_presses, selftest, command;
} status_t;

__attribute__((section(".status"))) volatile status_t status;

static volatile uint32_t ms;

void SysTick_Handler(void) { ms++; }

/* 设置一个引脚的工作方式（输入/输出/复用/模拟） */
static void pin_mode(gpio_t *port, int pin, uint32_t mode)
{
    volatile uint32_t *cr = pin < 8 ? &port->CRL : &port->CRH;
    int shift = (pin % 8) * 4;
    *cr = (*cr & ~(0xFu << shift)) | (mode << shift);
}

#define BIT_TICKS (8000000u / 9600u)

static volatile uint32_t rx_line = 12;
static volatile uint8_t rx_shift, rx_count, rx_command;
static volatile uint8_t test_buffer[4], test_length;

/* 解析语音模块发来的指令帧：EF 指令号 FE */
static void rx_byte(uint8_t byte)
{
    static uint8_t state, value;

    status.rx_bytes++;                          /* 统计收到的字节数 */
    if (rx_line != 12) {
        if (test_length < sizeof test_buffer) test_buffer[test_length++] = byte;
        return;
    }
    if (byte == 0xEF) {                         /* 帧头 EF */
        state = 1;
    } else if (state == 1) {                    /* 指令号 */
        value = byte;
        state = 2;
    } else {
        /* 帧尾 FE 且指令号有效 */
        if (state == 2 && byte == 0xFE && value >= CMD_NIGHT && value <= CMD_STOP) {
            rx_command = value;                 /* 交给主循环处理 */
            status.voice_frames++;
        }
        state = 0;
    }
}

/* 外部中断：检测到起始位（下降沿），启动 TIM3 定时采样 */
void EXTI15_10_IRQHandler(void)
{
    uint32_t bit = 1u << rx_line;
    if (!(EXTI_PR & EXTI_IMR & bit)) {
        EXTI_PR = EXTI_PR & 0xFC00;
        return;
    }
    EXTI_IMR &= ~bit;                           /* 接收期间关闭外部中断 */
    EXTI_PR = bit;
    rx_shift = 0;
    rx_count = 0;
    TIM3->ARR = BIT_TICKS + BIT_TICKS / 2 - 1;  /* 1.5位后采样第1个数据位 */
    TIM3->CNT = 0;
    TIM3->SR = 0;
    TIM3->CR1 = 1;
}

/* TIM3 中断：按 9600 波特率逐位采样，拼成一个字节 */
void TIM3_IRQHandler(void)
{
    TIM3->SR = 0;
    uint32_t level = (GPIOB->IDR >> rx_line) & 1u;
    if (rx_count < 8) {                         /* 接收8个数据位（低位在前） */
        rx_shift |= (uint8_t)(level << rx_count);
        if (rx_count++ == 0) TIM3->ARR = BIT_TICKS - 1;  /* 之后每隔1位采样一次 */
        return;
    }
    TIM3->CR1 = 0;
    if (level) rx_byte(rx_shift);               /* 停止位正确才接收 */
    EXTI_PR = 1u << rx_line;
    EXTI_IMR |= 1u << rx_line;                  /* 重新等待下一个起始位 */
}

/* 向语音模块发送数据（软件模拟串口发送） */
static void uart_send(const uint8_t *data, int length)
{
    while (length--) {
        uint32_t frame = ((uint32_t)*data++ << 1) | 0x200;  /* 起始位+8数据位+停止位 */
        uint32_t next = DWT_CYCCNT;
        for (int i = 0; i < 10; i++, frame >>= 1) {
            GPIOB->BSRR = (frame & 1) ? (1u << 13) : (1u << 29);  /* PB13 输出高/低电平 */
            next += BIT_TICKS;
            while ((int32_t)(DWT_CYCCNT - next) < 0) { }  /* 等待1个位时间 */
        }
    }
}

/* 串口自检（调试用） */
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


/* 设置蜂鸣器频率，0 表示静音 */
static void buzzer(uint32_t frequency)
{
    if (frequency) {
        TIM2->ARR = 1000000u / frequency - 1;   /* 自动重装值决定音调 */
        TIM2->CCR4 = 500000u / frequency;       /* 占空比50% */
    } else {
        TIM2->CCR4 = 0;
    }
    TIM2->EGR = 1;
}

/* 提醒音乐《小星星》的音符频率(Hz)，约 19 秒 */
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

/* 按键提示音（提醒响铃时不打断音乐） */
static void beep(uint32_t frequency, uint32_t length)
{
    if (status.alarm) return;
    buzzer(frequency);
    beep_start = ms;
    beep_length = length;
}

/* 开始阅读提醒：通知语音模块播报，随后播放音乐 */
static void start_alarm(void)
{
    static const uint8_t announce[] = { 0xAA, 0x55, 0x01, 0x55, 0xAA };  /* 通知模块播报的指令 */

    status.alarm = 1;                           /* 进入提醒状态 */
    stop_requested = 0;
    note = 0;
    note_start = 0;
    beep_length = 0;
    buzzer(0);
    uart_send(announce, sizeof announce);       /* 发送给语音模块 */
    status.tx_messages++;
    alarm_start = ms;
}

/* 结束提醒：静音，并重新开始 40 分钟计时 */
static void end_alarm(void)
{
    status.alarm = 0;
    status.reading_ms = 0;                      /* 重新计时 */
    buzzer(0);
}

/* 音乐播放控制（非阻塞，主循环中反复调用） */
static void run_sound(void)
{
    if (beep_length && ms - beep_start >= beep_length) {
        beep_length = 0;
        buzzer(0);
    }
    if (!status.alarm || ms - alarm_start < ANNOUNCE_MS) return;  /* 播报阶段先不放音乐 */

    /* 收到停止请求且已放满10秒 */
    if (stop_requested && ms - alarm_start >= ANNOUNCE_MS + MUSIC_MIN_MS) {
        end_alarm();
    } else if (!note_start || ms - note_start >= NOTE_MS(note - 1)) {
        if (note == SONG_LENGTH) {              /* 整首放完 */
            end_alarm();
        } else {
            buzzer(song[note]);                 /* 播放下一个音符 */
            note++;
            note_start = ms;
        }
    } else if (ms - note_start >= NOTE_MS(note - 1) - 40) {
        buzzer(0);                              /* 音符之间短暂停顿 */
    }
}


static uint32_t auto_level = 2;
static uint32_t light_filtered;

/* 根据光敏电阻读数选择亮度档位（数值越大环境越暗） */
static uint32_t level_for(uint32_t adc)
{
    return adc < AUTO_DIM_ADC ? 1 : adc < AUTO_DARK_ADC ? 2 : 3;
}

/* 切换工作模式，并记录是按键还是语音控制 */
static void set_mode(uint32_t mode, uint32_t source)
{
    if (mode != status.mode) {
        if (status.alarm) end_alarm();          /* 正在提醒则先结束 */
        status.reading_ms = 0;                  /* 阅读必须连续，换模式清零 */
        if (mode == MODE_AUTO) auto_level = level_for(light_filtered);  /* 进入自动模式立即选档 */
    }
    status.mode = mode;
    status.source = source;
}

/* 测试提醒：把计时直接拨到距提醒还有 5 秒 */
static void test_reminder(uint32_t source)
{
    if (status.alarm) return;
    set_mode(MODE_READ, source);
    status.reading_ms = READ_LIMIT_MS - TEST_LEAD_MS;  /* 距离40分钟只差5秒 */
}

/* 执行语音指令 */
static void voice_command(uint32_t command)
{
    status.last_command = command;              /* 记录最后一条指令 */
    switch (command) {
    case CMD_NIGHT: set_mode(MODE_NIGHT, BY_VOICE); break;  /* 小夜灯 */
    case CMD_READ:  set_mode(MODE_READ, BY_VOICE);  break;  /* 阅读灯 */
    case CMD_LIGHT: set_mode(MODE_LIGHT, BY_VOICE); break;  /* 照明灯 */
    case CMD_TEST:  test_reminder(BY_VOICE);        break;  /* 测试提醒 */
    case CMD_OFF:   set_mode(MODE_OFF, BY_VOICE);   break;  /* 关灯 */
    case CMD_AUTO:  set_mode(MODE_AUTO, BY_VOICE);  break;  /* 自动模式 */
    case CMD_STOP:                              /* 知道了 */
        if (status.alarm) stop_requested = 1;   /* 提醒中：音乐放满最短时间后停止 */
        else status.reading_ms = 0;             /* 计时中：立即归零 */
        break;
    default: break;
    }
}

/* PWM 调光：每 10ms 向目标亮度靠近一步，实现渐变 */
static void update_lamp(void)
{
    int target = level_duty[status.mode == MODE_AUTO ? auto_level : status.mode];  /* 目标亮度 */
    int duty = (int)status.duty;
    if (duty < target) duty = duty + 20 > target ? target : duty + 20;  /* 逐步变亮 */
    if (duty > target) duty = duty - 20 < target ? target : duty - 20;  /* 逐步变暗 */
    status.duty = (uint32_t)duty;
    TIM1->CCR2 = (uint32_t)duty;                /* 写入 PWM 比较值 */
}

/* 自动调光：带缓冲区的三档切换，避免临界处闪烁 */
static void update_auto(void)
{
    uint32_t adc = light_filtered;              /* 滤波后的光照值 */
    if (auto_level == 1 && adc > AUTO_DIM_ADC + AUTO_MARGIN) auto_level = 2;
    else if (auto_level == 2 && adc > AUTO_DARK_ADC + AUTO_MARGIN) auto_level = 3;
    else if (auto_level == 2 && adc < AUTO_DIM_ADC - AUTO_MARGIN) auto_level = 1;
    else if (auto_level == 3 && adc < AUTO_DARK_ADC - AUTO_MARGIN) auto_level = 2;
}


#define SCL(level) (GPIOB->BSRR = (level) ? (1u << 8) : (1u << 24))
#define SDA(level) (GPIOB->BSRR = (level) ? (1u << 7) : (1u << 23))

/* OLED 的软件 I2C 时序 */
static void i2c_delay(void) { for (volatile int i = 0; i < 2; i++) { } }
static void i2c_start(void) { SDA(1); SCL(1); i2c_delay(); SDA(0); i2c_delay(); SCL(0); }
static void i2c_stop(void)  { SDA(0); i2c_delay(); SCL(1); i2c_delay(); SDA(1); i2c_delay(); }

static int i2c_write(uint8_t byte)
{
    for (int i = 0; i < 8; i++, byte <<= 1) {
        SDA(byte & 0x80); i2c_delay(); SCL(1); i2c_delay(); SCL(0);
    }
    SDA(1); i2c_delay(); SCL(1); i2c_delay();
    int acknowledged = !(GPIOB->IDR & (1u << 7));  /* 从机应答 */
    SCL(0);
    return acknowledged;
}

static void oled_command(uint8_t command)
{
    i2c_start();
    i2c_write(status.oled_address); i2c_write(0x00); i2c_write(command);
    i2c_stop();
}

/* 在 OLED 的某一行显示中英文文字（每行高 16 像素） */
static void oled_row(int row, const char *text)
{
    if (!status.oled_address) return;
    for (int half = 0; half < 2; half++) {
        const uint8_t *p = (const uint8_t *)text;
        int column = 0;

        /* 设置页地址和列地址 */
        oled_command(0xB0 | (row * 2 + half)); oled_command(0x00); oled_command(0x10);
        i2c_start();
        i2c_write(status.oled_address); i2c_write(0x40);
        while (*p) {
            const uint8_t *glyph = 0;
            int width = 8;
            if (*p < 0x80) {                    /* 英文/数字：8×16 字模 */
                for (unsigned i = 0; ascii_chars[i]; i++)
                    if (ascii_chars[i] == (char)*p) glyph = ascii_glyphs[i];
                p++;
            } else {                            /* 汉字：16×16 字模 */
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

/* OLED 初始化 */
static void oled_init(void)
{
    static const uint8_t setup[] = {
        0xAE, 0xD5, 0x80, 0xA8, 0x3F, 0xD3, 0x00, 0x40, 0x8D, 0x14, 0x20, 0x02,
        0xA1, 0xC8, 0xDA, 0x12, 0x81, 0xCF, 0xD9, 0xF1, 0xDB, 0x40, 0xA4, 0xA6, 0xAF,
    };
    i2c_start();
    if (i2c_write(0x78)) status.oled_address = 0x78;  /* 设备地址 0x78 */
    i2c_stop();
    if (!status.oled_address) return;
    for (unsigned i = 0; i < sizeof setup; i++) oled_command(setup[i]);
}

/* 字符串与数字拼接工具 */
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

/* 屏幕四行内容：模式、控制方式、光强、阅读计时 */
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
        /* 光强换算成百分比 */
        append(append_number(append(line, "光强:"), (4095 - light_filtered) * 100 / 4095, 1), "%");
        break;
    default:
        if (status.alarm) {
            append(line, "请休息一下!");
        } else {
            uint32_t seconds = status.reading_ms / 1000;  /* 毫秒换算成秒 */
            char *end = append_number(append(line, "阅读计时:"), seconds / 60, 2);
            append_number(append(end, ":"), seconds % 60, 2);
        }
        break;
    }
    oled_row(row, line);
}


/* 时钟初始化：优先使用外部晶振 */
static void clock_init(void)
{
    RCC_CR |= 1u << 16;
    for (uint32_t i = 0; i < 200000; i++) {
        if (RCC_CR & (1u << 17)) {
            RCC_CFGR = (RCC_CFGR & ~3u) | 1u;
            while ((RCC_CFGR & 0xCu) != 0x4u) { }
            status.crystal_ok = 1;
            return;
        }
    }
}

/* 硬件初始化：定时器、PWM、ADC、按键、串口、中断 */
static void hardware_init(void)
{
    clock_init();
    SYST_RVR = 8000 - 1;                        /* 系统滴答：每1ms中断一次 */
    SYST_CVR = 0;
    SYST_CSR = 7;
    DEMCR |= 1u << 24;                          /* 开启内核周期计数器（串口发送定时用） */
    DWT_CTRL |= 1u;

    /* 开启 GPIO、ADC、TIM1 时钟 */
    RCC_APB2ENR |= (1u << 0) | (1u << 2) | (1u << 3) | (1u << 9) | (1u << 11);
    RCC_APB1ENR |= (1u << 0) | (1u << 1);       /* 开启 TIM2、TIM3 时钟 */

    TIM1->PSC = 7;                              /* 台灯 PWM：频率 1kHz */
    TIM1->ARR = 999;
    TIM1->CCR2 = 0;
    TIM1->CCMR1 = (6u << 12) | (1u << 11);      /* 通道2 PWM 模式 */
    TIM1->CCER = 1u << 4;
    TIM1->BDTR = 1u << 15;
    TIM1->EGR = 1;
    TIM1->CR1 = (1u << 7) | 1u;
    pin_mode(GPIOA, 9, ALTERNATE);

    TIM2->PSC = 7;                              /* 蜂鸣器 PWM */
    TIM2->ARR = 999;
    TIM2->CCR4 = 0;
    TIM2->CCMR2 = (6u << 12) | (1u << 11);
    TIM2->CCER = 1u << 12;
    TIM2->EGR = 1;
    TIM2->CR1 = (1u << 7) | 1u;
    pin_mode(GPIOA, 3, ALTERNATE);

    pin_mode(GPIOA, 2, ANALOG);                 /* 光敏电阻：模拟输入 */
    ADC1->SMPR2 = 7u << 6;                      /* 采样时间取最长，读数更稳 */
    ADC1->SQR3 = 2;
    ADC1->CR2 = 1;
    for (uint32_t start = ms; ms - start < 2; ) { }
    ADC1->CR2 |= 1u << 3; while (ADC1->CR2 & (1u << 3)) { }  /* ADC 复位校准 */
    ADC1->CR2 |= 1u << 2; while (ADC1->CR2 & (1u << 2)) { }  /* ADC 校准 */
    ADC1->CR2 = (7u << 17) | (1u << 20) | 1u;

    /* 先把发送、按键、I2C 引脚置高 */
    GPIOB->BSRR = (1u << 13) | (1u << 12) | (1u << 9) | (1u << 1) | (1u << 8) | (1u << 7);
    pin_mode(GPIOB, 13, OUTPUT);
    pin_mode(GPIOB, 12, INPUT_PULL);
    pin_mode(GPIOB, 9, INPUT_PULL);
    pin_mode(GPIOB, 1, INPUT_PULL);
    pin_mode(GPIOB, 8, OPEN_DRAIN);
    pin_mode(GPIOB, 7, OPEN_DRAIN);

    TIM3->PSC = 0;
    TIM3->DIER = 1;
    AFIO_EXTICR4 = (AFIO_EXTICR4 & ~0x000Fu) | 0x0001u;  /* PB12 接外部中断 */
    EXTI_FTSR |= 1u << 12;                      /* 下降沿触发 */
    EXTI_PR = 1u << 12;
    EXTI_IMR |= 1u << 12;
    NVIC_ISER0 = 1u << 29;                      /* 使能 TIM3 中断 */
    NVIC_ISER1 = 1u << (40 - 32);               /* 使能外部中断 */
}

/* 读取一次光敏电阻的 ADC 值（0~4095） */
static uint32_t read_adc(void)
{
    ADC1->CR2 |= 1u << 22;
    while (!(ADC1->SR & (1u << 1))) { }         /* 等待转换完成 */
    return ADC1->DR;
}

/* 按键消抖：连续 3 次(30ms)读到按下才算一次有效按键 */
static int key_pressed(int pin, uint8_t *history, uint8_t *down)
{
    *history = (uint8_t)((*history << 1) | !(GPIOB->IDR & (1u << pin)));
    if ((*history & 7) == 7 && !*down) { *down = 1; return 1; }
    if ((*history & 7) == 0) *down = 0;
    return 0;
}

/* 主函数 */
int main(void)
{
    /* 清零运行状态 */
    for (unsigned i = 0; i < sizeof status / 4; i++) ((volatile uint32_t *)&status)[i] = 0;
    status.magic = 0x504D414C;

    hardware_init();                            /* 初始化硬件 */
    for (uint32_t start = ms; ms - start < 100; ) { }
    oled_init();
    light_filtered = read_adc();                /* 光照滤波初值 */

    uint8_t history1 = 0, history2 = 0, down1 = 0, down2 = 0;
    uint32_t last_tick = ms, last_row = ms, last_auto = ms, last_time = ms;
    int row = 0;

    for (;;) {
        uint32_t now = ms;
        status.uptime_ms = now;

        if (status.mode == MODE_READ && !status.alarm) {  /* 阅读模式且未在提醒时计时 */
            status.reading_ms += now - last_time;
            if (status.reading_ms >= READ_LIMIT_MS) {  /* 满40分钟 */
                status.reading_ms = READ_LIMIT_MS;
                start_alarm();                  /* 触发提醒 */
            }
        }
        last_time = now;

        if (rx_command) {                       /* 处理语音指令 */
            uint32_t command = rx_command;
            rx_command = 0;
            voice_command(command);
        }
        if (status.command) {                   /* 电脑调试注入的指令 */
            uint32_t command = status.command;
            status.command = 0;
            if (command == CMD_SELFTEST) serial_selftest();
            else voice_command(command);
        }

        run_sound();                            /* 处理提示音和音乐 */

        if (now - last_tick >= 10) {            /* 每10ms执行一次 */
            last_tick = now;
            status.adc = read_adc();            /* 采集光照 */
            light_filtered = (light_filtered * 15 + status.adc) / 16;  /* 一阶滤波，去抖动 */
            update_lamp();                      /* 刷新灯光亮度 */

            if (key_pressed(9, &history1, &down1)) {  /* K1：按顺序切换模式 */
                status.key1_presses++;
                set_mode((status.mode + 1) % 5, BY_KEY);
                beep(2000, 40);                 /* 提示音 */
            }
            if (key_pressed(1, &history2, &down2)) {  /* K2：停止音乐或测试提醒 */
                status.key2_presses++;
                if (status.alarm) stop_requested = 1;
                else if (status.mode == MODE_READ) test_reminder(BY_KEY);
            }
        }

        if (now - last_auto >= 500) {           /* 每0.5秒做一次自动调光判断 */
            last_auto = now;
            update_auto();
        }

        if (now - last_row >= 100) {            /* 每100ms刷新屏幕一行 */
            last_row = now;
            show_row(row);
            row = (row + 1) % 4;
        }
    }
}
