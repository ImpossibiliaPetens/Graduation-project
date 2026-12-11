// 车位检测与空气质量的纯逻辑(不依赖 Arduino,可在电脑上用 g++ 测试)
#pragma once
#include <stdint.h>

// 光敏电阻被挡住时,ADC 电压是变小还是变大
enum CoverDir : uint8_t {
    COVER_VOLTAGE_FALLS = 0,  // 光敏电阻接 3V3 侧、下拉电阻接地(4 车位直插板)
    COVER_VOLTAGE_RISES = 1,  // 上拉电阻接 3V3、光敏电阻接地(70×60 单车位板)
};

// 单个车位:先在"空车位"状态下标定基准值,再用迟滞 + 去抖判断有没有车
class SlotDetector {
public:
    SlotDetector(CoverDir dir, int onDelta, int offDelta, uint32_t debounceMs)
        : dir_(dir), onDelta_(onDelta), offDelta_(offDelta), debounceMs_(debounceMs) {}

    // 开始标定:durationMs 内的读数取平均作为"空车位"基准,期间状态强制为"空"
    void startCalibration(uint32_t now, uint32_t durationMs) {
        calibrating_ = true;
        calEnd_ = now + durationMs;
        calSum_ = 0;
        calCount_ = 0;
        occupied_ = false;
        pending_ = false;
    }

    // raw 是 0..4095 的 ADC 读数(调用者先做平均)
    void update(uint16_t raw, uint32_t now) {
        raw_ = raw;
        fault_ = (raw < FAULT_LOW || raw > FAULT_HIGH);

        if (calibrating_) {
            if (!fault_) {
                calSum_ += raw;
                calCount_++;
            }
            if ((int32_t)(now - calEnd_) >= 0) {
                calibrating_ = false;
                if (calCount_ > 0) {
                    baseline_ = (uint16_t)(calSum_ / calCount_);
                    haveBaseline_ = true;
                }
            }
            return;
        }
        if (!haveBaseline_ || fault_) return;  // 没标定或传感器异常:保持原状态

        int cover = coverAmount();
        bool want = occupied_ ? (cover > offDelta_) : (cover >= onDelta_);
        if (want == occupied_) {
            pending_ = false;
            return;
        }
        if (!pending_) {
            pending_ = true;
            pendingSince_ = now;
        } else if ((uint32_t)(now - pendingSince_) >= debounceMs_) {
            occupied_ = want;
            pending_ = false;
            changed_ = true;
        }
    }

    // 挡光量:正值表示比基准更"暗"(被挡住)
    int coverAmount() const {
        int d = (int)raw_ - (int)baseline_;
        return dir_ == COVER_VOLTAGE_RISES ? d : -d;
    }

    // 基准太靠近 ADC 满量程/0 时,装上车也拉不开阈值
    bool weakBaseline() const {
        if (!haveBaseline_) return false;
        int headroom = dir_ == COVER_VOLTAGE_RISES ? 4095 - (int)baseline_ : (int)baseline_;
        return headroom < onDelta_ + 100;
    }

    bool occupied() const { return occupied_; }
    bool calibrating() const { return calibrating_; }
    bool haveBaseline() const { return haveBaseline_; }
    bool fault() const { return fault_; }
    uint16_t baseline() const { return baseline_; }
    uint16_t raw() const { return raw_; }
    // 状态刚变化过(读取后清零)
    bool takeChanged() {
        bool c = changed_;
        changed_ = false;
        return c;
    }

    static const uint16_t FAULT_LOW = 30;     // 低于此值:光敏电阻/分压电路开路或短路
    static const uint16_t FAULT_HIGH = 4065;

private:
    CoverDir dir_;
    int onDelta_, offDelta_;
    uint32_t debounceMs_;
    bool calibrating_ = false, haveBaseline_ = false, occupied_ = false;
    bool pending_ = false, changed_ = false, fault_ = false;
    uint32_t calEnd_ = 0, calSum_ = 0, calCount_ = 0, pendingSince_ = 0;
    uint16_t baseline_ = 0, raw_ = 0;
};

// MQ-135:只能看相对变化,不能当精确浓度。预热结束后记基准,超过阈值报警(带迟滞)
class GasMonitor {
public:
    GasMonitor(uint32_t warmupMs, int alarmOn, int alarmOff)
        : warmupMs_(warmupMs), alarmOn_(alarmOn), alarmOff_(alarmOff) {}

    // raw:ADC 读数;doTriggered:模块 DO 是否已触发(已按有效电平换算)
    void update(uint16_t raw, bool doTriggered, uint32_t now) {
        raw_ = raw;
        if (!ready_) {
            if (now >= warmupMs_) {
                // 预热结束的前 BASE_MS 内取平均作基准
                if (!sampling_) {
                    sampling_ = true;
                    sampStart_ = now;
                    sum_ = 0;
                    cnt_ = 0;
                }
                sum_ += raw;
                cnt_++;
                if (now - sampStart_ >= BASE_MS && cnt_ > 0) {
                    baseline_ = (uint16_t)(sum_ / cnt_);
                    ready_ = true;
                }
            }
            return;
        }
        int rise = (int)raw - (int)baseline_;
        if (alarm_) {
            if (rise < alarmOff_ && !doTriggered) alarm_ = false;
        } else if (rise >= alarmOn_ || doTriggered) {
            alarm_ = true;
        }
    }

    bool warmingUp() const { return !ready_; }
    bool alarm() const { return alarm_; }
    uint16_t baseline() const { return baseline_; }
    // 预热倒计时(秒)
    uint32_t warmupLeftSec(uint32_t now) const { return now >= warmupMs_ ? 0 : (warmupMs_ - now + 999) / 1000; }
    // 相对基准的变化量(ADC 计数,可为负)
    int rise() const { return ready_ ? (int)raw_ - (int)baseline_ : 0; }

    static const uint32_t BASE_MS = 3000;

private:
    uint32_t warmupMs_;
    int alarmOn_, alarmOff_;
    bool ready_ = false, sampling_ = false, alarm_ = false;
    uint32_t sampStart_ = 0, sum_ = 0, cnt_ = 0;
    uint16_t baseline_ = 0, raw_ = 0;
};
