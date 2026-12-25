#ifndef HARPE_PROTOCOL_H
#define HARPE_PROTOCOL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

enum {
    harpe_vendor_id = 0x0b05,
    harpe_omni_pid = 0x1ace,
    harpe_wired_pid = 0x1a92,
    harpe_wireless_pid = 0x1a94,
    harpe_vendor_page = 0xff02,
    harpe_receiver_report_id = 0x01,
    harpe_omni_mouse_report_id = 0x03,
    harpe_wired_report_id = 0x00,
    harpe_report_size = 64,
    harpe_profile_count = 5,
    harpe_stage_count = 4,
    harpe_dpi_step = 50,
    harpe_min_dpi = 50,
    harpe_max_dpi = 36000,
    harpe_base_max_rate = 1000,
    harpe_rate_count = 7,
    harpe_angle_min = -30,
    harpe_angle_max = 30,
    harpe_accel_max = 9,
    harpe_decel_max = 9,
    harpe_low_battery_step = 10,
    harpe_low_battery_max = 50,
    harpe_brightness_max = 100
};

typedef enum {
    conn_mode_auto = 0,
    conn_mode_omni = 1,
    conn_mode_wired = 2
} ConnectionMode;

typedef struct {
    uint8_t bytes[harpe_report_size];
} Report;

typedef struct {
    uint8_t r;
    uint8_t g;
    uint8_t b;
} RgbColor;

typedef enum {
    booster_unknown = 0,
    booster_inactive = 1,
    booster_active = 2
} BoosterState;

typedef enum {
    power_off_1m = 0x00,
    power_off_2m = 0x01,
    power_off_3m = 0x02,
    power_off_5m = 0x03,
    power_off_10m = 0x04,
    power_off_never = 0xff
} PowerOffSetting;

typedef enum {
    lod_low = 0x00,
    lod_high = 0x01
} LiftOffDistance;

typedef enum {
    debounce_off = 0x00,
    debounce_ms8 = 0x01,
    debounce_ms12 = 0x02,
    debounce_ms16 = 0x03,
    debounce_ms20 = 0x04,
    debounce_ms24 = 0x05,
    debounce_ms28 = 0x06,
    debounce_ms32 = 0x07
} DebounceCode;

typedef enum {
    light_static = 0x00,
    light_breathing = 0x01,
    light_color_cycle = 0x02,
    light_rainbow = 0x03,
    light_react = 0x04,
    light_comet = 0x05,
    light_battery_state = 0x06,
    light_off = 0xf0
} LightingMode;

typedef enum {
    zone_logo = 0x00,
    zone_scrollwheel = 0x01,
    zone_underglow = 0x02,
    zone_all = 0x03,
    zone_dock = 0x04
} LightingZone;

typedef enum {
    anim_cw = 0x00,
    anim_ccw = 0x01
} AnimationDirection;

typedef enum {
    anim_slow = 0x09,
    anim_medium = 0x07,
    anim_fast = 0x05
} AnimationSpeed;

typedef struct {
    LightingMode mode;
    int brightness;
    RgbColor color;
    bool random_color;
    AnimationSpeed speed;
    AnimationDirection direction;
    Report raw;
    bool valid;
} LightingSetting;

typedef struct {
    bool battery_valid;
    bool sleeping;
    int battery_percent;
    bool charging;
    PowerOffSetting power_off;
    int low_battery_warning;
    bool power_valid;
} PowerStatus;

typedef struct {
    int profile;
    int active_stage;
    int dpi[harpe_stage_count];
    RgbColor dpi_color[harpe_stage_count];
    bool dpi_colors_valid;

    BoosterState booster;
    int base_rate_code;
    int boosted_rate_code;
    int rate_code;

    bool angle_snapping;
    int angle_degrees;

    bool lod_valid;
    LiftOffDistance lod;

    bool debounce_valid;
    uint8_t debounce_raw;

    bool accel_valid;
    int acceleration;
    int deceleration;

    PowerStatus power;
    LightingSetting rgb;

    Report raw_profile;
    Report raw_config;
    Report raw_dpi;
    Report raw_dpi_colors;
    Report raw_power;
    Report raw_lod;
    Report raw_accel;
} MouseSettings;

typedef enum {
    op_show_status = 0,
    op_rgb_status,
    op_rgb_set,
    op_set_profile,
    op_set_dpi_active,
    op_set_dpi,
    op_set_rate,
    op_set_power_sleep,
    op_set_power_low_battery,
    op_set_angle_snapping,
    op_set_angle_adjust,
    op_set_lod,
    op_set_debounce,
    op_set_accel,
    op_set_decel
} Operation;

typedef struct {
    Operation operation;
    ConnectionMode mode;
    bool no_save;
    bool show_raw;

    int profile;
    int dpi_stage;
    int dpi_value;
    bool has_color;
    RgbColor color;

    int rate_code;
    PowerOffSetting power_off;
    int low_battery_warning;

    bool angle_snapping;
    int angle_degrees;
    LiftOffDistance lod;
    DebounceCode debounce;
    int accel_value;

    LightingMode rgb_mode;
    bool has_zone;
    LightingZone rgb_zone;
    bool has_brightness;
    int brightness;
    bool has_speed;
    AnimationSpeed speed;
    bool has_direction;
    AnimationDirection direction;
    bool has_random;
    bool random_color;
} Command;

/* Polling rate helpers */
int harpe_rate_hz(int code);
int harpe_code_for_rate(int hz);

/* Packet error / framing helpers */
bool harpe_is_error_report(const Report *report);
bool harpe_is_payload_error(const Report *report);
bool harpe_is_empty_report(const Report *report);
bool harpe_response_matches(const Report *request, const Report *response,
                            size_t header_length);
bool harpe_frame_outgoing(uint8_t report_id, const Report *canonical,
                          uint8_t *wire, size_t wire_cap, size_t *wire_len);
bool harpe_unframe_incoming(uint8_t report_id, const uint8_t *wire,
                            size_t wire_len, Report *canonical);

/* Value / enum parsing and names */
bool harpe_parse_hex_color(const char *arg, RgbColor *out);
bool harpe_parse_power_off(const char *arg, PowerOffSetting *out);
bool harpe_parse_lod(const char *arg, LiftOffDistance *out);
bool harpe_parse_debounce_ms(const char *arg, DebounceCode *out);
bool harpe_parse_lighting_mode(const char *arg, LightingMode *out);
bool harpe_parse_lighting_zone(const char *arg, LightingZone *out);
bool harpe_parse_speed(const char *arg, AnimationSpeed *out);
bool harpe_parse_direction(const char *arg, AnimationDirection *out);
bool harpe_parse_bool(const char *arg, bool *out);
bool harpe_parse_conn_mode(const char *arg, ConnectionMode *out);

const char *harpe_conn_mode_name(ConnectionMode mode);
const char *harpe_power_off_name(PowerOffSetting setting);
const char *harpe_lod_name(LiftOffDistance lod);
const char *harpe_debounce_name(uint8_t code);
bool harpe_debounce_is_standard(uint8_t code);
const char *harpe_lighting_mode_name(LightingMode mode);
const char *harpe_lighting_zone_name(LightingZone zone);
const char *harpe_speed_name(AnimationSpeed speed);
const char *harpe_direction_name(AnimationDirection direction);

/* Harpe Ace lighting capability predicates (matching seerge/g-helper AsusMouse.cs) */
bool harpe_lighting_mode_supported(LightingMode mode);
bool harpe_lighting_supports_color(LightingMode mode);
bool harpe_lighting_supports_speed(LightingMode mode);
bool harpe_lighting_supports_direction(LightingMode mode);
bool harpe_lighting_supports_random(LightingMode mode);

/* Query packet builders */
Report harpe_build_paired_list_query(void);
Report harpe_build_booster_query(void);
Report harpe_build_save_packet(uint8_t report_id);
Report harpe_build_read_profile(uint8_t report_id);
Report harpe_build_read_config(uint8_t report_id);
Report harpe_build_read_dpi(uint8_t report_id);
Report harpe_build_read_dpi_colors(uint8_t report_id);
Report harpe_build_read_power(uint8_t report_id);
Report harpe_build_read_lod(uint8_t report_id);
Report harpe_build_read_accel(uint8_t report_id);
Report harpe_build_read_rgb(uint8_t report_id);

/* Write packet builders */
Report harpe_build_set_profile(uint8_t report_id, int profile_1based);
Report harpe_build_set_dpi_active(uint8_t report_id, int stage_1based);
bool harpe_build_set_dpi(uint8_t report_id, int stage_1based, int dpi,
                         RgbColor color, Report *out);
bool harpe_build_set_rate(uint8_t report_id, int rate_code, Report *out);
bool harpe_build_set_power(uint8_t report_id, PowerOffSetting power_off,
                           int low_battery_warning, Report *out);
Report harpe_build_set_angle_snapping(uint8_t report_id, bool enabled);
bool harpe_build_set_angle_adjust(uint8_t report_id, int degrees, Report *out);
Report harpe_build_set_lod(uint8_t report_id, LiftOffDistance lod);
bool harpe_build_set_debounce(uint8_t report_id, DebounceCode debounce, Report *out);
bool harpe_build_set_accel(uint8_t report_id, int value, Report *out);
bool harpe_build_set_decel(uint8_t report_id, int value, Report *out);
bool harpe_build_set_rgb(uint8_t report_id, const LightingSetting *setting,
                         LightingZone zone, Report *out);

/* Response parsers */
bool harpe_parse_paired_list(const Report *report, uint16_t target_pid,
                             uint8_t target_report_id);
BoosterState harpe_parse_booster(const Report *report);
bool harpe_parse_profile(const Report *report, int *profile_1based,
                         int *active_stage_1based);
bool harpe_parse_dpi(const Report *report, int dpi_out[harpe_stage_count]);
bool harpe_parse_dpi_colors(const Report *report,
                            RgbColor colors_out[harpe_stage_count]);
bool harpe_parse_config(const Report *report, BoosterState booster,
                        int *base_rate_code, int *boosted_rate_code,
                        int *effective_rate_code, bool *angle_snapping,
                        int *angle_degrees, uint8_t *debounce_raw);
bool harpe_parse_power(const Report *report, PowerStatus *out);
bool harpe_parse_lod_report(const Report *report, LiftOffDistance *out);
bool harpe_parse_accel(const Report *report, int *accel_out, int *decel_out);
bool harpe_parse_rgb(const Report *report, LightingSetting *out);

/* Read-Modify-Write helpers */
bool harpe_rmw_power(const PowerStatus *current, bool set_sleep,
                     PowerOffSetting new_sleep, bool set_low_bat,
                     int new_low_bat, PowerStatus *wanted_out);
bool harpe_rmw_rgb(const LightingSetting *current, const Command *cmd,
                   LightingSetting *wanted_out);

/* Equality helper for readback verification */
bool harpe_rgb_matches(const LightingSetting *actual,
                       const LightingSetting *wanted);

/* CLI parsing and printing */
void harpe_usage(FILE *out);
bool harpe_parse_command(int argc, char **argv, Command *command,
                         char *err_buf, size_t err_cap);
void harpe_format_hex(const Report *report, char *buf, size_t cap);
void harpe_print_rgb_status(FILE *out, const LightingSetting *rgb, bool show_raw);
void harpe_print_status(FILE *out, const MouseSettings *settings,
                        ConnectionMode mode, bool show_raw);

#endif
