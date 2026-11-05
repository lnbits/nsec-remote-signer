#pragma once
#include "device_settings.h"
#include <lvgl.h>

namespace SettingsActions {
inline bool saveWakeSwitch(lv_obj_t* toggle) {
    bool enabled = lv_obj_has_state(toggle, LV_STATE_CHECKED);
    if (Settings::saveWakeScreenOnSigning(enabled)) return true;
    if (Settings::getWakeScreenOnSigning()) lv_obj_add_state(toggle, LV_STATE_CHECKED);
    else lv_obj_clear_state(toggle, LV_STATE_CHECKED);
    return false;
}

enum class PasswordSave { Saved, Invalid, Failed };
inline PasswordSave savePasswordDraft(lv_obj_t* field) {
    String draft(lv_textarea_get_text(field));
    if (draft.length() < 8 || draft.length() > 63) return PasswordSave::Invalid;
    return Settings::saveAPPassword(draft) ? PasswordSave::Saved : PasswordSave::Failed;
}
}
