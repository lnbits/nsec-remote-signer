#include "AXS15231B_touch.h"



AXS15231B_Touch* AXS15231B_Touch::instance = nullptr;



bool AXS15231B_Touch::begin() {
    instance = this;

    Serial.printf("Touch begin() - SDA:%d, SCL:%d, INT:%d, ADDR:0x%02X\n", sda, scl, int_pin, addr);
    
    // Attach interrupt. Interrupt -> display touched
    attachInterrupt(digitalPinToInterrupt(int_pin), isrTouched, FALLING);
    Serial.printf("Touch interrupt attached to pin %d\n", int_pin);

    // Start I2C
    bool i2c_result = Wire.begin(sda, scl);
    Serial.printf("I2C begin result: %s\n", i2c_result ? "SUCCESS" : "FAILED");
    
    return i2c_result;
}

ISR_PREFIX
void AXS15231B_Touch::isrTouched() {
    // This ISR gets executed if the display reports a touch interrupt
    if (instance) {
        instance->touch_int = true;
        instance->isr_count++;
    }
}

void AXS15231B_Touch::setRotation(uint8_t rot) {
    rotation = rot;
}

bool AXS15231B_Touch::touched() {
    // Check if the display is touched / got touched
    return update();
}

void AXS15231B_Touch::readData(uint16_t *x, uint16_t *y) {
    // Return the latest data points
    *x = point_X;
    *y = point_Y;
}

void AXS15231B_Touch::enOffsetCorrection(bool en) {
    // Enable offset correction
    en_offset_correction = en;
}

void AXS15231B_Touch::setOffsets(uint16_t x_real_min, uint16_t x_real_max, uint16_t x_ideal_max, uint16_t y_real_min, uint16_t y_real_max, uint16_t y_ideal_max) {
    // Offsets used for offset correction if enabled
    // Offsets should be determinded with rotation = 0
    this->x_real_min = x_real_min;
    this->x_real_max = x_real_max;
    this->y_real_min = y_real_min;
    this->y_real_max = y_real_max;
    this->x_ideal_max = x_ideal_max;
    this->y_ideal_max = y_ideal_max;
}

void AXS15231B_Touch::correctOffset(uint16_t *x, uint16_t *y) {
    // Map values to correct for offset
    *x = map(*x, x_real_min, x_real_max, 0, x_ideal_max);
    *y = map(*y, y_real_min, y_real_max, 0, y_ideal_max);
}

bool AXS15231B_Touch::update() {
    // An interrupt announces a report; it is not the contact's pressed state.
    // Keep the contact through gaps between IRQs and poll an active contact so
    // a missed lift IRQ cannot leave it stuck. The controller needs time between
    // reads even though LVGL's input timer is configured for 1 ms.
    const uint32_t now = millis();
    if (!touch_int && !pressed) return false;
    if (has_polled && uint32_t(now - last_poll) < 10) return pressed;
    touch_int = false;
    has_polled = true;
    last_poll = now;

    uint8_t tmp_buf[8] = {};
    static const uint8_t read_touchpad_cmd[8] = {0xB5, 0xAB, 0xA5, 0x5A, 0x00, 0x00, 0x00, 0x08};
    Wire.beginTransmission(addr);
    Wire.write(read_touchpad_cmd, sizeof(read_touchpad_cmd));
    if (Wire.endTransmission() != 0 || Wire.requestFrom(addr, sizeof(tmp_buf)) != sizeof(tmp_buf)) {
        // A transient bus error is not a release/new press. Fail safe after a
        // bounded outage instead of holding other controls indefinitely.
        if (uint32_t(now - last_valid) >= 100) pressed = false;
        return pressed;
    }
    for (size_t i = 0; i < sizeof(tmp_buf); ++i) tmp_buf[i] = Wire.read();
    const uint8_t fingers = AXS_GET_FINGER_NUMBER(tmp_buf);
    const uint8_t event = AXS_GET_EVENT(tmp_buf);
    if (fingers == 0 || event == 1) {
        last_valid = now;
        pressed = false;
        return false;
    }
    if (fingers != 1 || (event != 0 && event != 2)) {
        if (uint32_t(now - last_valid) >= 100) pressed = false;
        return pressed;
    }
    last_valid = now;
    pressed = true;

    // Extract X and Y coordinates from response
    uint16_t raw_X = AXS_GET_POINT_X(tmp_buf);
    uint16_t raw_Y = AXS_GET_POINT_Y(tmp_buf);

    // Validate data
    if (en_offset_correction) {
        if (raw_X > x_real_max) raw_X = x_real_max;
        if (raw_X < x_real_min) raw_X = x_real_min;
        if (raw_Y > y_real_max) raw_Y = y_real_max;
        if (raw_Y < y_real_min) raw_Y = y_real_min;
    }

    // Correct offset if enabled
    uint16_t x_max, y_max;
    if (en_offset_correction) {
        correctOffset(&raw_X, &raw_Y);
        x_max = x_ideal_max;
        y_max = y_ideal_max;
    } else {
        x_max = x_real_max;
        y_max = y_real_max;
    }

    // Align X and Y according to rotation
    switch (rotation) {
        case 0:
            point_X = raw_X;
            point_Y = raw_Y;
            break;
        case 1:
            point_X = raw_Y;
            point_Y = x_max - raw_X;
            break;
        case 2:
            point_X = x_max - raw_X;
            point_Y = y_max - raw_Y;
            break;
        case 3:
            point_X = y_max - raw_Y;
            point_Y = raw_X;
            break;
        default:
            break;
    }

    return true;
}