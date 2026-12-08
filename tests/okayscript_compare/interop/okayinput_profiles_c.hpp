#pragma once
// pad_profiles_c.okay's C interface, shared by okayinput_profiles_compare.cpp and okayinput_remap_model_compare.cpp
// (included after okay/Input/ControllerMapping.hpp and okay/Input/InputActions.hpp, and c_abi.hpp for OKAY_C). Our own
// code.
#include <cstdint>

extern "C" {
using okay::ControllerMapping;
using okay::InputBinding;
OKAY_C uint64_t okay_input_profiles_new();
OKAY_C void okay_input_profiles_free(uint64_t h);
OKAY_C void okay_input_profiles_reset(uint64_t h);
OKAY_C void okay_input_profiles_connect(uint64_t h, int32_t slot, int32_t instance, uint16_t v, uint16_t p, const uint8_t* name,
                                        uint64_t nn, int32_t sdl, const int16_t* a, uint64_t na, const uint8_t* b, uint64_t nb,
                                        const uint8_t* hs, uint64_t nh, bool builtin, bool notify);
OKAY_C void okay_input_profiles_disconnect(uint64_t h, int32_t slot, bool notify);
OKAY_C void okay_input_profiles_update(uint64_t h, int32_t slot, const int16_t* a, uint64_t na, const uint8_t* b, uint64_t nb,
                                       const uint8_t* hs, uint64_t nh, int32_t power);
OKAY_C void okay_input_profiles_extras(uint64_t h, int32_t slot, int32_t touchpads, bool gyro, bool accel, bool trig);
OKAY_C bool okay_input_profiles_mapping(uint64_t h, int32_t slot, ControllerMapping* out);
OKAY_C uint64_t okay_input_profiles_button_name(uint64_t h, int32_t slot, int32_t b, int32_t family, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_input_profiles_binding_label(uint64_t h, const InputBinding* b, int32_t lastPad, int32_t lastFamily,
                                                  uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_input_profiles_describe(uint64_t h, int32_t slot, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_input_profiles_raw_text(uint64_t h, int32_t slot, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_input_profiles_battery(uint64_t h, int32_t slot, uint8_t* out, uint64_t room);
OKAY_C bool okay_input_profiles_begin_setup(uint64_t h, int32_t slot);
OKAY_C void okay_input_profiles_cancel_setup(uint64_t h, int32_t slot);
OKAY_C void okay_input_profiles_setup_skip(uint64_t h, int32_t slot);
OKAY_C void okay_input_profiles_setup_back(uint64_t h, int32_t slot);
OKAY_C uint64_t okay_input_profiles_setup_state(uint64_t h, int32_t slot, uint8_t* out, uint64_t room);
OKAY_C bool okay_input_profiles_save_setup(uint64_t h, int32_t slot);
OKAY_C void okay_input_profiles_clear_saved(uint64_t h, int32_t slot);
OKAY_C bool okay_input_profiles_has_saved(uint64_t h, int32_t slot);
OKAY_C void okay_input_profiles_save_mapping(uint64_t h, const uint8_t* key, uint64_t nk, const ControllerMapping* m);
OKAY_C bool okay_input_profiles_load_mapping(uint64_t h, const uint8_t* key, uint64_t nk, ControllerMapping* out);
OKAY_C void okay_input_profiles_set_stored(uint64_t h, const uint8_t* key, uint64_t nk, const uint8_t* t, uint64_t nt);
OKAY_C int64_t okay_input_profiles_stored(uint64_t h, const uint8_t* key, uint64_t nk, uint8_t* out, uint64_t room);
OKAY_C bool okay_input_profiles_pop_event(uint64_t h, uint8_t* out, uint64_t room);
OKAY_C uint64_t okay_input_profiles_toasts(uint64_t h, uint8_t* out, uint64_t room);
OKAY_C void okay_input_profiles_request_lightbar(uint64_t h, int32_t slot, int32_t r, int32_t g, int32_t b);
OKAY_C bool okay_input_profiles_take_lightbar(uint64_t h, int32_t slot, int32_t* out, uint64_t n);
OKAY_C void okay_input_profiles_set_mirror(uint64_t h, bool on);
OKAY_C bool okay_input_profiles_mirror(uint64_t h);
OKAY_C void okay_input_profiles_request_trigger(uint64_t h, int32_t slot, float l, float r, float sec);
OKAY_C bool okay_input_profiles_take_trigger(uint64_t h, int32_t slot, float* out, uint64_t n);
OKAY_C void okay_input_profiles_request_swap(uint64_t h, int32_t a, int32_t b);
OKAY_C bool okay_input_profiles_take_swap(uint64_t h, int32_t* out, uint64_t n);
OKAY_C uint64_t okay_input_profiles_dump(uint64_t h, uint8_t* out, uint64_t room);
}
