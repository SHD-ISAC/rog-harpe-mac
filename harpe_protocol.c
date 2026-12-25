#include "harpe_protocol.h"

#include <ctype.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>

static const int k_rates[harpe_rate_count] = {
    125, 250, 500, 1000, 2000, 4000, 8000
};

static bool equals_icase(const char *a, const char *b)
{
    while (*a != '\0' && *b != '\0') {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b))
            return false;
        ++a;
        ++b;
    }
    return *a == '\0' && *b == '\0';
}

static unsigned int read_u16_le(const uint8_t *bytes)
{
    return (unsigned int)bytes[0] | ((unsigned int)bytes[1] << 8);
}

static int read_i16_le(const uint8_t *bytes)
{
    uint16_t raw = (uint16_t)read_u16_le(bytes);
    if (raw & 0x8000u)
        return (int)raw - 65536;
    return (int)raw;
}

static bool parse_int_range(const char *arg, int minimum, int maximum, int *out)
{
    if (!arg || *arg == '\0')
        return false;
    /* Reject leading whitespace or '+' for strict CLI validation. */
    if (isspace((unsigned char)*arg) || *arg == '+')
        return false;
    char *end = NULL;
    errno = 0;
    long value = strtol(arg, &end, 10);
    if (errno != 0 || end == arg || *end != '\0' || value < minimum || value > maximum)
        return false;
    *out = (int)value;
    return true;
}

static void set_err(char *buf, size_t cap, const char *msg)
{
    if (!buf || cap == 0)
        return;
    size_t len = strlen(msg);
    if (len >= cap)
        len = cap - 1;
    memcpy(buf, msg, len);
    buf[len] = '\0';
}

int harpe_rate_hz(int code)
{
    if (code < 0 || code >= harpe_rate_count)
        return -1;
    return k_rates[code];
}

int harpe_code_for_rate(int hz)
{
    for (int i = 0; i < harpe_rate_count; ++i) {
        if (k_rates[i] == hz)
            return i;
    }
    return -1;
}

bool harpe_is_error_report(const Report *report)
{
    return report && report->bytes[1] == 0xff && report->bytes[2] == 0xaa;
}

bool harpe_is_payload_error(const Report *report)
{
    return report && report->bytes[5] == 0xff && report->bytes[6] == 0xaa;
}

bool harpe_is_empty_report(const Report *report)
{
    return report && report->bytes[1] == 0x00 && report->bytes[2] == 0x00 &&
           report->bytes[3] == 0x00;
}

bool harpe_response_matches(const Report *request, const Report *response,
                            size_t header_length)
{
    if (!request || !response || header_length > harpe_report_size)
        return false;
    return memcmp(request->bytes, response->bytes, header_length) == 0;
}

bool harpe_frame_outgoing(uint8_t report_id, const Report *canonical,
                          uint8_t *wire, size_t wire_cap, size_t *wire_len)
{
    if (!canonical || !wire || !wire_len || wire_cap < harpe_report_size)
        return false;
    if (report_id != 0) {
        /* Numbered HID report (e.g., OMNI 0x01 / 0x03): byte 0 is report ID. */
        memcpy(wire, canonical->bytes, harpe_report_size);
        wire[0] = report_id;
        *wire_len = harpe_report_size;
    } else {
        /* Unnumbered HID report (wired 0x1A92 on macOS IOKit): omit byte 0. */
        memcpy(wire, &canonical->bytes[1], harpe_report_size - 1);
        wire[harpe_report_size - 1] = 0x00;
        *wire_len = harpe_report_size;
    }
    return true;
}

bool harpe_unframe_incoming(uint8_t report_id, const uint8_t *wire,
                            size_t wire_len, Report *canonical)
{
    if (!wire || !canonical || wire_len == 0)
        return false;
    memset(canonical, 0, sizeof(*canonical));
    if (report_id != 0) {
        size_t n = wire_len < harpe_report_size ? wire_len : harpe_report_size;
        if (wire[0] != report_id)
            return false;
        memcpy(canonical->bytes, wire, n);
    } else {
        size_t max_payload = harpe_report_size - 1;
        size_t n = wire_len < max_payload ? wire_len : max_payload;
        canonical->bytes[0] = 0x00;
        memcpy(&canonical->bytes[1], wire, n);
    }
    return true;
}

static int hex_nibble(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F')
        return 10 + (c - 'A');
    return -1;
}

bool harpe_parse_hex_color(const char *arg, RgbColor *out)
{
    if (!arg || !out)
        return false;
    if (arg[0] == '#')
        ++arg;
    if (strlen(arg) != 6)
        return false;
    int nibbles[6];
    for (int i = 0; i < 6; ++i) {
        nibbles[i] = hex_nibble(arg[i]);
        if (nibbles[i] < 0)
            return false;
    }
    out->r = (uint8_t)((nibbles[0] << 4) | nibbles[1]);
    out->g = (uint8_t)((nibbles[2] << 4) | nibbles[3]);
    out->b = (uint8_t)((nibbles[4] << 4) | nibbles[5]);
    return true;
}

bool harpe_parse_power_off(const char *arg, PowerOffSetting *out)
{
    if (!arg || !out)
        return false;
    if (equals_icase(arg, "never") || equals_icase(arg, "off")) {
        *out = power_off_never;
        return true;
    }
    int mins = -1;
    if (!parse_int_range(arg, 1, 10, &mins))
        return false;
    switch (mins) {
    case 1:
        *out = power_off_1m;
        return true;
    case 2:
        *out = power_off_2m;
        return true;
    case 3:
        *out = power_off_3m;
        return true;
    case 5:
        *out = power_off_5m;
        return true;
    case 10:
        *out = power_off_10m;
        return true;
    default:
        return false;
    }
}

bool harpe_parse_lod(const char *arg, LiftOffDistance *out)
{
    if (!arg || !out)
        return false;
    if (equals_icase(arg, "low")) {
        *out = lod_low;
        return true;
    }
    if (equals_icase(arg, "high")) {
        *out = lod_high;
        return true;
    }
    return false;
}

bool harpe_parse_debounce_ms(const char *arg, DebounceCode *out)
{
    if (!arg || !out)
        return false;
    int ms = -1;
    if (!parse_int_range(arg, 12, 32, &ms))
        return false;
    switch (ms) {
    case 12:
        *out = debounce_ms12;
        return true;
    case 16:
        *out = debounce_ms16;
        return true;
    case 20:
        *out = debounce_ms20;
        return true;
    case 24:
        *out = debounce_ms24;
        return true;
    case 28:
        *out = debounce_ms28;
        return true;
    case 32:
        *out = debounce_ms32;
        return true;
    default:
        return false;
    }
}

bool harpe_parse_lighting_mode(const char *arg, LightingMode *out)
{
    if (!arg || !out)
        return false;
    if (equals_icase(arg, "static")) {
        *out = light_static;
        return true;
    }
    if (equals_icase(arg, "breathing") || equals_icase(arg, "breath")) {
        *out = light_breathing;
        return true;
    }
    if (equals_icase(arg, "cycle") || equals_icase(arg, "colorcycle")) {
        *out = light_color_cycle;
        return true;
    }
    if (equals_icase(arg, "reactive") || equals_icase(arg, "react")) {
        *out = light_react;
        return true;
    }
    if (equals_icase(arg, "battery") || equals_icase(arg, "batterystate")) {
        *out = light_battery_state;
        return true;
    }
    if (equals_icase(arg, "off")) {
        *out = light_off;
        return true;
    }
    return false;
}

bool harpe_parse_lighting_zone(const char *arg, LightingZone *out)
{
    if (!arg || !out)
        return false;
    if (equals_icase(arg, "all")) {
        *out = zone_all;
        return true;
    }
    if (equals_icase(arg, "scrollwheel") || equals_icase(arg, "scroll")) {
        *out = zone_scrollwheel;
        return true;
    }
    if (equals_icase(arg, "logo")) {
        *out = zone_logo;
        return true;
    }
    return false;
}

bool harpe_parse_speed(const char *arg, AnimationSpeed *out)
{
    if (!arg || !out)
        return false;
    if (equals_icase(arg, "slow")) {
        *out = anim_slow;
        return true;
    }
    if (equals_icase(arg, "medium") || equals_icase(arg, "med")) {
        *out = anim_medium;
        return true;
    }
    if (equals_icase(arg, "fast")) {
        *out = anim_fast;
        return true;
    }
    return false;
}

bool harpe_parse_direction(const char *arg, AnimationDirection *out)
{
    if (!arg || !out)
        return false;
    if (equals_icase(arg, "clockwise") || equals_icase(arg, "cw")) {
        *out = anim_cw;
        return true;
    }
    if (equals_icase(arg, "counterclockwise") || equals_icase(arg, "ccw")) {
        *out = anim_ccw;
        return true;
    }
    return false;
}

bool harpe_parse_bool(const char *arg, bool *out)
{
    if (!arg || !out)
        return false;
    if (equals_icase(arg, "on") || equals_icase(arg, "true") || equals_icase(arg, "1")) {
        *out = true;
        return true;
    }
    if (equals_icase(arg, "off") || equals_icase(arg, "false") || equals_icase(arg, "0")) {
        *out = false;
        return true;
    }
    return false;
}

bool harpe_parse_conn_mode(const char *arg, ConnectionMode *out)
{
    if (!arg || !out)
        return false;
    if (equals_icase(arg, "auto")) {
        *out = conn_mode_auto;
        return true;
    }
    if (equals_icase(arg, "omni")) {
        *out = conn_mode_omni;
        return true;
    }
    if (equals_icase(arg, "wired")) {
        *out = conn_mode_wired;
        return true;
    }
    return false;
}

const char *harpe_conn_mode_name(ConnectionMode mode)
{
    switch (mode) {
    case conn_mode_omni:
        return "OMNI (0b05:1ace)";
    case conn_mode_wired:
        return "Wired (0b05:1a92)";
    case conn_mode_auto:
    default:
        return "Auto";
    }
}

const char *harpe_power_off_name(PowerOffSetting setting)
{
    switch (setting) {
    case power_off_1m:
        return "1 min";
    case power_off_2m:
        return "2 min";
    case power_off_3m:
        return "3 min";
    case power_off_5m:
        return "5 min";
    case power_off_10m:
        return "10 min";
    case power_off_never:
        return "never";
    default:
        return "unknown";
    }
}

const char *harpe_lod_name(LiftOffDistance lod)
{
    switch (lod) {
    case lod_low:
        return "Low";
    case lod_high:
        return "High";
    default:
        return "unknown";
    }
}

bool harpe_debounce_is_standard(uint8_t code)
{
    return code >= (uint8_t)debounce_ms12 && code <= (uint8_t)debounce_ms32;
}

const char *harpe_debounce_name(uint8_t code)
{
    switch (code) {
    case debounce_off:
        return "0 ms (off, non-standard)";
    case debounce_ms8:
        return "8 ms (non-standard)";
    case debounce_ms12:
        return "12 ms";
    case debounce_ms16:
        return "16 ms";
    case debounce_ms20:
        return "20 ms";
    case debounce_ms24:
        return "24 ms";
    case debounce_ms28:
        return "28 ms";
    case debounce_ms32:
        return "32 ms";
    default:
        return "unknown";
    }
}

const char *harpe_lighting_mode_name(LightingMode mode)
{
    switch (mode) {
    case light_static:
        return "Static";
    case light_breathing:
        return "Breathing";
    case light_color_cycle:
        return "ColorCycle";
    case light_rainbow:
        return "Rainbow";
    case light_react:
        return "React";
    case light_comet:
        return "Comet";
    case light_battery_state:
        return "BatteryState";
    case light_off:
        return "Off";
    default:
        return "unknown";
    }
}

const char *harpe_lighting_zone_name(LightingZone zone)
{
    switch (zone) {
    case zone_all:
        return "all";
    case zone_scrollwheel:
        return "scrollwheel";
    case zone_logo:
        return "logo";
    case zone_underglow:
        return "underglow";
    case zone_dock:
        return "dock";
    default:
        return "unknown";
    }
}

const char *harpe_speed_name(AnimationSpeed speed)
{
    switch (speed) {
    case anim_slow:
        return "Slow";
    case anim_medium:
        return "Medium";
    case anim_fast:
        return "Fast";
    default:
        return "unknown";
    }
}

const char *harpe_direction_name(AnimationDirection direction)
{
    switch (direction) {
    case anim_cw:
        return "Clockwise";
    case anim_ccw:
        return "CounterClockwise";
    default:
        return "unknown";
    }
}

/* Matches seerge/g-helper HarpeAceAimLab.cs and AsusMouse.cs defaults. */
bool harpe_lighting_mode_supported(LightingMode mode)
{
    return mode == light_static || mode == light_breathing ||
           mode == light_color_cycle || mode == light_react ||
           mode == light_battery_state || mode == light_off;
}

bool harpe_lighting_supports_color(LightingMode mode)
{
    return mode == light_static || mode == light_breathing ||
           mode == light_comet || mode == light_react;
}

bool harpe_lighting_supports_speed(LightingMode mode)
{
    return mode == light_rainbow;
}

bool harpe_lighting_supports_direction(LightingMode mode)
{
    return mode == light_rainbow || mode == light_comet;
}

bool harpe_lighting_supports_random(LightingMode mode)
{
    return mode == light_comet;
}

/* Query packet builders */
Report harpe_build_paired_list_query(void)
{
    return (Report){{harpe_receiver_report_id, 0xa0, 0x00}};
}

Report harpe_build_booster_query(void)
{
    return (Report){{harpe_omni_mouse_report_id, 0x7d, 0x20, 0x02}};
}

Report harpe_build_save_packet(uint8_t report_id)
{
    return (Report){{report_id, 0x50, 0x03}};
}

Report harpe_build_read_profile(uint8_t report_id)
{
    return (Report){{report_id, 0x12, 0x00, 0x00}};
}

Report harpe_build_read_config(uint8_t report_id)
{
    return (Report){{report_id, 0x12, 0x04, 0x00}};
}

Report harpe_build_read_dpi(uint8_t report_id)
{
    return (Report){{report_id, 0x12, 0x04, 0x02}};
}

Report harpe_build_read_dpi_colors(uint8_t report_id)
{
    return (Report){{report_id, 0x12, 0x04, 0x03}};
}

Report harpe_build_read_power(uint8_t report_id)
{
    return (Report){{report_id, 0x12, 0x07}};
}

Report harpe_build_read_lod(uint8_t report_id)
{
    return (Report){{report_id, 0x12, 0x06}};
}

Report harpe_build_read_accel(uint8_t report_id)
{
    return (Report){{report_id, 0x12, 0x04, 0x01}};
}

Report harpe_build_read_rgb(uint8_t report_id)
{
    /* Read index for Scrollwheel is 0 (sole zone in SupportedLightingZones). */
    return (Report){{report_id, 0x12, 0x03, 0x00}};
}

/* Write packet builders */
Report harpe_build_set_profile(uint8_t report_id, int profile_1based)
{
    return (Report){{report_id, 0x50, 0x02, (uint8_t)(profile_1based - 1)}};
}

Report harpe_build_set_dpi_active(uint8_t report_id, int stage_1based)
{
    return (Report){{report_id, 0x51, 0x31, 0x09, 0x00, (uint8_t)stage_1based}};
}

bool harpe_build_set_dpi(uint8_t report_id, int stage_1based, int dpi,
                         RgbColor color, Report *out)
{
    if (!out || stage_1based < 1 || stage_1based > harpe_stage_count ||
        dpi < harpe_min_dpi || dpi > harpe_max_dpi || dpi % harpe_dpi_step != 0)
        return false;
    int encoded = (dpi - harpe_dpi_step) / harpe_dpi_step;
    *out = (Report){{
        report_id,
        0x51,
        0x31,
        (uint8_t)(stage_1based - 1),
        0x00,
        (uint8_t)(encoded & 0xff),
        (uint8_t)((encoded >> 8) & 0xff),
        color.r,
        color.g,
        color.b
    }};
    return true;
}

bool harpe_build_set_rate(uint8_t report_id, int rate_code, Report *out)
{
    if (!out || rate_code < 0 || rate_code >= harpe_rate_count)
        return false;
    *out = (Report){{report_id, 0x51, 0x31, 0x04, 0x00, (uint8_t)rate_code}};
    return true;
}

static bool valid_power_off(PowerOffSetting setting)
{
    return setting == power_off_1m || setting == power_off_2m ||
           setting == power_off_3m || setting == power_off_5m ||
           setting == power_off_10m || setting == power_off_never;
}

static bool valid_low_battery(int percent)
{
    return percent >= 0 && percent <= harpe_low_battery_max &&
           percent % harpe_low_battery_step == 0;
}

bool harpe_build_set_power(uint8_t report_id, PowerOffSetting power_off,
                           int low_battery_warning, Report *out)
{
    if (!out || !valid_power_off(power_off) || !valid_low_battery(low_battery_warning))
        return false;
    *out = (Report){{
        report_id,
        0x51,
        0x37,
        0x00,
        0x00,
        (uint8_t)power_off,
        0x00,
        (uint8_t)low_battery_warning
    }};
    return true;
}

Report harpe_build_set_angle_snapping(uint8_t report_id, bool enabled)
{
    return (Report){{report_id, 0x51, 0x31, 0x06, 0x00, (uint8_t)(enabled ? 0x01 : 0x00)}};
}

bool harpe_build_set_angle_adjust(uint8_t report_id, int degrees, Report *out)
{
    if (!out || degrees < harpe_angle_min || degrees > harpe_angle_max)
        return false;
    uint16_t raw = (uint16_t)(int16_t)degrees;
    *out = (Report){{
        report_id,
        0x51,
        0x31,
        0x0b,
        0x00,
        (uint8_t)(raw & 0xff),
        (uint8_t)((raw >> 8) & 0xff)
    }};
    return true;
}

Report harpe_build_set_lod(uint8_t report_id, LiftOffDistance lod)
{
    return (Report){{report_id, 0x51, 0x35, 0xff, 0x00, 0xff, (uint8_t)lod}};
}

bool harpe_build_set_debounce(uint8_t report_id, DebounceCode debounce, Report *out)
{
    if (!out || !harpe_debounce_is_standard((uint8_t)debounce))
        return false;
    *out = (Report){{report_id, 0x51, 0x31, 0x05, 0x00, (uint8_t)debounce}};
    return true;
}

bool harpe_build_set_accel(uint8_t report_id, int value, Report *out)
{
    if (!out || value < 0 || value > harpe_accel_max)
        return false;
    *out = (Report){{report_id, 0x51, 0x31, 0x07, 0x00, (uint8_t)value}};
    return true;
}

bool harpe_build_set_decel(uint8_t report_id, int value, Report *out)
{
    if (!out || value < 0 || value > harpe_decel_max)
        return false;
    *out = (Report){{report_id, 0x51, 0x31, 0x08, 0x00, (uint8_t)value}};
    return true;
}

bool harpe_build_set_rgb(uint8_t report_id, const LightingSetting *setting,
                         LightingZone zone, Report *out)
{
    if (!setting || !out || !harpe_lighting_mode_supported(setting->mode) ||
        setting->brightness < 0 || setting->brightness > harpe_brightness_max)
        return false;

    uint8_t dir_byte = harpe_lighting_supports_direction(setting->mode)
                           ? (uint8_t)setting->direction
                           : 0x00;
    uint8_t rnd_byte = (setting->random_color && harpe_lighting_supports_random(setting->mode))
                           ? 0x01
                           : 0x00;
    uint8_t spd_byte = harpe_lighting_supports_speed(setting->mode)
                           ? (uint8_t)setting->speed
                           : 0x00;

    *out = (Report){{
        report_id,
        0x51,
        0x28,
        (uint8_t)zone,
        0x00,
        (uint8_t)setting->mode,
        (uint8_t)setting->brightness,
        setting->color.r,
        setting->color.g,
        setting->color.b,
        dir_byte,
        rnd_byte,
        spd_byte
    }};
    return true;
}

/* Response parsers */
bool harpe_parse_paired_list(const Report *report, uint16_t target_pid,
                             uint8_t target_report_id)
{
    if (!report || report->bytes[1] != 0xa0 || report->bytes[2] != 0x00)
        return false;
    size_t count = report->bytes[3];
    if (count > (harpe_report_size - 5) / 4)
        return false;
    for (size_t i = 0; i < count; ++i) {
        const uint8_t *entry = &report->bytes[5 + 4 * i];
        if (read_u16_le(entry) == target_pid && entry[2] == target_report_id)
            return true;
    }
    return false;
}

BoosterState harpe_parse_booster(const Report *report)
{
    if (!report || report->bytes[1] != 0x7d || report->bytes[2] != 0x20)
        return booster_unknown;
    if (report->bytes[5] == 0x01)
        return booster_active;
    if (report->bytes[5] == 0x00)
        return booster_inactive;
    return booster_unknown;
}

bool harpe_parse_profile(const Report *report, int *profile_1based,
                         int *active_stage_1based)
{
    if (!report || !profile_1based || !active_stage_1based)
        return false;
    if (report->bytes[1] != 0x12 || report->bytes[2] != 0x00 || report->bytes[3] != 0x00)
        return false;
    int profile = (int)report->bytes[11] + 1;
    int stage = (int)report->bytes[12];
    if (profile < 1 || profile > harpe_profile_count || stage < 1 || stage > harpe_stage_count)
        return false;
    *profile_1based = profile;
    *active_stage_1based = stage;
    return true;
}

bool harpe_parse_dpi(const Report *report, int dpi_out[harpe_stage_count])
{
    if (!report || !dpi_out)
        return false;
    if (report->bytes[1] != 0x12 || report->bytes[2] != 0x04 || report->bytes[3] != 0x02)
        return false;
    for (int i = 0; i < harpe_stage_count; ++i) {
        int value = (int)(read_u16_le(&report->bytes[5 + 4 * i]) + 1) * harpe_dpi_step;
        if (value < harpe_min_dpi || value > harpe_max_dpi)
            return false;
        dpi_out[i] = value;
    }
    return true;
}

bool harpe_parse_dpi_colors(const Report *report,
                            RgbColor colors_out[harpe_stage_count])
{
    if (!report || !colors_out)
        return false;
    if (report->bytes[1] != 0x12 || report->bytes[2] != 0x04 || report->bytes[3] != 0x03)
        return false;
    for (int i = 0; i < harpe_stage_count; ++i) {
        int offset = 5 + 3 * i;
        colors_out[i].r = report->bytes[offset];
        colors_out[i].g = report->bytes[offset + 1];
        colors_out[i].b = report->bytes[offset + 2];
    }
    return true;
}

bool harpe_parse_config(const Report *report, BoosterState booster,
                        int *base_rate_code, int *boosted_rate_code,
                        int *effective_rate_code, bool *angle_snapping,
                        int *angle_degrees, uint8_t *debounce_raw)
{
    if (!report || !base_rate_code || !boosted_rate_code || !effective_rate_code ||
        !angle_snapping || !angle_degrees || !debounce_raw)
        return false;
    if (report->bytes[1] != 0x12 || report->bytes[2] != 0x04 || report->bytes[3] != 0x00)
        return false;

    int raw_rate = report->bytes[13];
    int base = raw_rate & 0x07;
    int boosted = (raw_rate >> 4) & 0x0f;
    if (boosted == 0)
        boosted = base;
    int effective = (booster == booster_active) ? boosted : base;
    if (effective >= harpe_rate_count ||
        (booster == booster_unknown && boosted != base))
        effective = -1;

    *base_rate_code = base;
    *boosted_rate_code = boosted;
    *effective_rate_code = effective;
    *debounce_raw = report->bytes[15];
    *angle_snapping = (report->bytes[17] == 0x01);
    *angle_degrees = read_i16_le(&report->bytes[19]);
    return true;
}

bool harpe_parse_power(const Report *report, PowerStatus *out)
{
    if (!report || !out)
        return false;
    if (report->bytes[1] != 0x12 || report->bytes[2] != 0x07)
        return false;
    memset(out, 0, sizeof(*out));
    out->battery_percent = report->bytes[5];
    out->power_off = (PowerOffSetting)report->bytes[6];
    out->low_battery_warning = report->bytes[7];
    out->charging = (report->bytes[10] > 0);
    if (out->battery_percent <= 0 && !out->charging) {
        out->sleeping = true;
        out->battery_valid = false;
        out->power_valid = false;
        return true;
    }
    out->battery_valid = true;
    out->power_valid = valid_power_off(out->power_off);
    return true;
}

bool harpe_parse_lod_report(const Report *report, LiftOffDistance *out)
{
    if (!report || !out)
        return false;
    if (report->bytes[1] != 0x12 || report->bytes[2] != 0x06)
        return false;
    if (report->bytes[8] > (uint8_t)lod_high)
        return false;
    *out = (LiftOffDistance)report->bytes[8];
    return true;
}

bool harpe_parse_accel(const Report *report, int *accel_out, int *decel_out)
{
    if (!report || !accel_out || !decel_out)
        return false;
    if (report->bytes[1] != 0x12 || report->bytes[2] != 0x04 || report->bytes[3] != 0x01)
        return false;
    *accel_out = report->bytes[5];
    *decel_out = report->bytes[7];
    return true;
}

bool harpe_parse_rgb(const Report *report, LightingSetting *out)
{
    if (!report || !out)
        return false;
    if (report->bytes[1] != 0x12 || report->bytes[2] != 0x03)
        return false;

    memset(out, 0, sizeof(*out));
    out->raw = *report;
    uint8_t raw_mode = report->bytes[5];
    out->mode = (raw_mode > 0x06) ? light_off : (LightingMode)raw_mode;
    out->brightness = report->bytes[6];
    out->color.r = report->bytes[7];
    out->color.g = report->bytes[8];
    out->color.b = report->bytes[9];

    out->direction = harpe_lighting_supports_direction(out->mode)
                         ? (report->bytes[11] == 0x01 ? anim_ccw : anim_cw)
                         : anim_cw;
    out->random_color = harpe_lighting_supports_random(out->mode) &&
                        (report->bytes[12] == 0x01);
    if (harpe_lighting_supports_speed(out->mode)) {
        uint8_t raw_speed = report->bytes[13];
        if (raw_speed == anim_slow || raw_speed == anim_medium || raw_speed == anim_fast)
            out->speed = (AnimationSpeed)raw_speed;
        else
            out->speed = anim_medium;
    } else {
        out->speed = anim_medium;
    }
    out->valid = true;
    return true;
}

/* Read-Modify-Write helpers */
bool harpe_rmw_power(const PowerStatus *current, bool set_sleep,
                     PowerOffSetting new_sleep, bool set_low_bat,
                     int new_low_bat, PowerStatus *wanted_out)
{
    if (!current || !current->power_valid || !wanted_out)
        return false;
    *wanted_out = *current;
    if (set_sleep)
        wanted_out->power_off = new_sleep;
    if (set_low_bat)
        wanted_out->low_battery_warning = new_low_bat;
    return valid_power_off(wanted_out->power_off) &&
           valid_low_battery(wanted_out->low_battery_warning);
}

bool harpe_rmw_rgb(const LightingSetting *current, const Command *cmd,
                   LightingSetting *wanted_out)
{
    if (!cmd || !wanted_out)
        return false;
    LightingSetting base = {
        .mode = light_color_cycle,
        .brightness = 50,
        .color = {0, 0, 0},
        .random_color = false,
        .speed = anim_medium,
        .direction = anim_cw,
        .valid = true
    };
    if (current && current->valid) {
        base = *current;
        if (base.brightness < 0)
            base.brightness = 0;
        else if (base.brightness > harpe_brightness_max)
            base.brightness = harpe_brightness_max;
    }

    base.mode = cmd->rgb_mode;
    if (cmd->has_brightness)
        base.brightness = cmd->brightness;
    if (cmd->has_color) {
        base.color = cmd->color;
    } else if (!harpe_lighting_supports_color(base.mode)) {
        base.color = (RgbColor){0, 0, 0};
    }
    if (cmd->has_speed)
        base.speed = cmd->speed;
    if (cmd->has_direction)
        base.direction = cmd->direction;
    if (cmd->has_random)
        base.random_color = cmd->random_color;

    if (!harpe_lighting_mode_supported(base.mode) ||
        base.brightness < 0 || base.brightness > harpe_brightness_max)
        return false;

    *wanted_out = base;
    return true;
}

bool harpe_rgb_matches(const LightingSetting *actual,
                       const LightingSetting *wanted)
{
    if (!actual || !wanted || !actual->valid)
        return false;
    if (actual->mode != wanted->mode || actual->brightness != wanted->brightness)
        return false;
    if (harpe_lighting_supports_color(wanted->mode)) {
        if (actual->color.r != wanted->color.r ||
            actual->color.g != wanted->color.g ||
            actual->color.b != wanted->color.b)
            return false;
    }
    if (harpe_lighting_supports_speed(wanted->mode) && actual->speed != wanted->speed)
        return false;
    if (harpe_lighting_supports_direction(wanted->mode) &&
        actual->direction != wanted->direction)
        return false;
    if (harpe_lighting_supports_random(wanted->mode) &&
        actual->random_color != wanted->random_color)
        return false;
    return true;
}

/* CLI parsing */
void harpe_usage(FILE *out)
{
    fputs(
        "ROG Harpe Ace Aim Lab Edition (OMNI 0b05:1ace / Wired 0b05:1a92)\n"
        "Global options:\n"
        "  --mode <auto|omni|wired>  Select connection mode (default: auto)\n"
        "  --no-save                 Apply live without flashing onboard memory\n"
        "  --raw                     Print raw hex HID reports (status / rgb commands)\n"
        "\n"
        "Status:\n"
        "  rog-harpe-mac [status] [--raw]\n"
        "\n"
        "RGB (zone: scrollwheel; writes default to zone 'all' / 0x03 per G-Helper & OpenRGB):\n"
        "  rog-harpe-mac rgb status [--raw]\n"
        "  rog-harpe-mac rgb set <cycle|static|breathing|reactive|battery|off> [RRGGBB] [opts]\n"
        "  rog-harpe-mac rgb cycle [opts]\n"
        "  rog-harpe-mac rgb static <RRGGBB> [opts]\n"
        "  rog-harpe-mac rgb breathing <RRGGBB> [opts]\n"
        "  rog-harpe-mac rgb reactive <RRGGBB> [opts]\n"
        "  rog-harpe-mac rgb battery [opts]\n"
        "  rog-harpe-mac rgb off [--brightness 0-100] [--zone <all|scrollwheel|logo>] [--no-save] [--raw]\n"
        "  RGB opts: --brightness <0-100> --speed <slow|medium|fast>\n"
        "            --direction <clockwise|counterclockwise|cw|ccw> --random <on|off>\n"
        "            --zone <all|scrollwheel|logo> --no-save --raw\n"
        "\n"
        "Profile & DPI:\n"
        "  rog-harpe-mac profile set <1-5> [--no-save]\n"
        "  rog-harpe-mac dpi STAGE DPI [--color RRGGBB] [--no-save]\n"
        "  rog-harpe-mac dpi set <1-4> <DPI> [--color RRGGBB] [--no-save]\n"
        "  rog-harpe-mac dpi active <1-4> [--no-save]\n"
        "  rog-harpe-mac stage <1-4> [--no-save]\n"
        "  DPI range: 50-36000 in steps of 50.\n"
        "\n"
        "Power:\n"
        "  rog-harpe-mac power sleep <1|2|3|5|10|never> [--no-save]\n"
        "  rog-harpe-mac power low-battery <0|10|20|30|40|50> [--no-save]\n"
        "\n"
        "Sensor & performance:\n"
        "  rog-harpe-mac rate HZ [--no-save]          Set 125/250/500/1000/2000/4000/8000 Hz\n"
        "  2000 Hz and above require an active ROG Polling Rate Booster.\n"
        "  rog-harpe-mac angle snapping <on|off> [--no-save]\n"
        "  rog-harpe-mac angle adjust <-30..30> [--no-save]\n"
        "  rog-harpe-mac lod <low|high> [--no-save]\n"
        "  rog-harpe-mac debounce <12|16|20|24|28|32> [--no-save]\n"
        "  rog-harpe-mac accel <0-9> [--no-save]\n"
        "  rog-harpe-mac decel <0-9> [--no-save]\n",
        out);
}

static bool parse_rgb_options(int pos_start, int pos_count, char **pos,
                              Command *cmd, char *err_buf, size_t err_cap)
{
    int i = pos_start;
    while (i < pos_count) {
        const char *opt = pos[i];
        if (strcmp(opt, "--brightness") == 0) {
            if (i + 1 >= pos_count ||
                !parse_int_range(pos[i + 1], 0, harpe_brightness_max, &cmd->brightness)) {
                set_err(err_buf, err_cap, "Invalid --brightness value (expected 0-100).");
                return false;
            }
            cmd->has_brightness = true;
            i += 2;
        } else if (strcmp(opt, "--speed") == 0) {
            if (i + 1 >= pos_count || !harpe_parse_speed(pos[i + 1], &cmd->speed)) {
                set_err(err_buf, err_cap, "Invalid --speed value (expected slow|medium|fast).");
                return false;
            }
            cmd->has_speed = true;
            i += 2;
        } else if (strcmp(opt, "--direction") == 0) {
            if (i + 1 >= pos_count ||
                !harpe_parse_direction(pos[i + 1], &cmd->direction)) {
                set_err(err_buf, err_cap,
                        "Invalid --direction value (expected clockwise|counterclockwise|cw|ccw).");
                return false;
            }
            cmd->has_direction = true;
            i += 2;
        } else if (strcmp(opt, "--random") == 0) {
            if (i + 1 >= pos_count || !harpe_parse_bool(pos[i + 1], &cmd->random_color)) {
                set_err(err_buf, err_cap, "Invalid --random value (expected on|off).");
                return false;
            }
            cmd->has_random = true;
            i += 2;
        } else if (strcmp(opt, "--color") == 0) {
            if (i + 1 >= pos_count || !harpe_parse_hex_color(pos[i + 1], &cmd->color)) {
                set_err(err_buf, err_cap, "Invalid --color value (expected RRGGBB hex).");
                return false;
            }
            cmd->has_color = true;
            i += 2;
        } else if (strcmp(opt, "--zone") == 0) {
            if (i + 1 >= pos_count || !harpe_parse_lighting_zone(pos[i + 1], &cmd->rgb_zone)) {
                set_err(err_buf, err_cap,
                        "Invalid --zone value (expected all|scrollwheel|logo).");
                return false;
            }
            cmd->has_zone = true;
            i += 2;
        } else {
            set_err(err_buf, err_cap, "Unknown or unexpected RGB option.");
            return false;
        }
    }
    return true;
}

static bool parse_dpi_write(int start, int count, char **args, Command *cmd,
                            char *err_buf, size_t err_cap)
{
    if (count < start + 2) {
        set_err(err_buf, err_cap, "Expected STAGE and DPI values.");
        return false;
    }
    if (!parse_int_range(args[start], 1, harpe_stage_count, &cmd->dpi_stage) ||
        !parse_int_range(args[start + 1], harpe_min_dpi, harpe_max_dpi, &cmd->dpi_value) ||
        cmd->dpi_value % harpe_dpi_step != 0) {
        set_err(err_buf, err_cap,
                "Invalid DPI stage (1-4) or value (50-36000 in steps of 50).");
        return false;
    }
    int i = start + 2;
    while (i < count) {
        if (strcmp(args[i], "--color") == 0) {
            if (i + 1 >= count || !harpe_parse_hex_color(args[i + 1], &cmd->color)) {
                set_err(err_buf, err_cap, "Invalid --color value (expected RRGGBB hex).");
                return false;
            }
            cmd->has_color = true;
            i += 2;
        } else {
            set_err(err_buf, err_cap, "Unexpected argument in dpi command.");
            return false;
        }
    }
    cmd->operation = op_set_dpi;
    return true;
}

bool harpe_parse_command(int argc, char **argv, Command *command,
                         char *err_buf, size_t err_cap)
{
    if (!command)
        return false;
    memset(command, 0, sizeof(*command));
    command->mode = conn_mode_auto;
    command->rgb_zone = zone_all;
    if (err_buf && err_cap > 0)
        err_buf[0] = '\0';

    /* Strip global flags (--mode, --no-save, --raw) while preserving argument order. */
    enum { max_args = 32 };
    char *args[max_args];
    int n = 0;

    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--mode") == 0) {
            if (i + 1 >= argc || !harpe_parse_conn_mode(argv[i + 1], &command->mode)) {
                set_err(err_buf, err_cap, "Invalid --mode value (expected auto|omni|wired).");
                return false;
            }
            ++i;
        } else if (strcmp(argv[i], "--no-save") == 0) {
            command->no_save = true;
        } else if (strcmp(argv[i], "--raw") == 0) {
            command->show_raw = true;
        } else {
            if (n >= max_args) {
                set_err(err_buf, err_cap, "Too many arguments.");
                return false;
            }
            args[n++] = argv[i];
        }
    }

    if (n == 0 || (n == 1 && strcmp(args[0], "status") == 0)) {
        if (command->no_save) {
            set_err(err_buf, err_cap, "--no-save is only valid for write commands.");
            return false;
        }
        command->operation = op_show_status;
        return true;
    }

    if (strcmp(args[0], "rgb") == 0) {
        if (n == 2 && strcmp(args[1], "status") == 0) {
            if (command->no_save) {
                set_err(err_buf, err_cap, "--no-save is only valid for write commands.");
                return false;
            }
            command->operation = op_rgb_status;
            return true;
        }
        if (n < 2) {
            set_err(err_buf, err_cap, "Expected rgb subcommand.");
            return false;
        }

        int opt_start = 2;
        bool color_required = false;
        if (strcmp(args[1], "set") == 0) {
            if (n < 3 || !harpe_parse_lighting_mode(args[2], &command->rgb_mode)) {
                set_err(err_buf, err_cap,
                        "Invalid RGB mode (expected cycle|static|breathing|reactive|battery|off).");
                return false;
            }
            opt_start = 3;
            if (opt_start < n && args[opt_start][0] != '-') {
                if (!harpe_parse_hex_color(args[opt_start], &command->color)) {
                    set_err(err_buf, err_cap, "Invalid RGB color (expected RRGGBB hex).");
                    return false;
                }
                command->has_color = true;
                ++opt_start;
            }
        } else {
            if (!harpe_parse_lighting_mode(args[1], &command->rgb_mode)) {
                set_err(err_buf, err_cap, "Unknown rgb subcommand.");
                return false;
            }
            color_required = harpe_lighting_supports_color(command->rgb_mode);
            if (color_required) {
                if (n < 3 || !harpe_parse_hex_color(args[2], &command->color)) {
                    set_err(err_buf, err_cap,
                            "This RGB mode requires a hex color (<RRGGBB>).");
                    return false;
                }
                command->has_color = true;
                opt_start = 3;
            }
        }

        if (!parse_rgb_options(opt_start, n, args, command, err_buf, err_cap))
            return false;
        command->operation = op_rgb_set;
        return true;
    }

    if (command->show_raw) {
        set_err(err_buf, err_cap, "--raw is only valid for status and rgb commands.");
        return false;
    }

    if (strcmp(args[0], "profile") == 0) {
        if (n == 3 && strcmp(args[1], "set") == 0 &&
            parse_int_range(args[2], 1, harpe_profile_count, &command->profile)) {
            command->operation = op_set_profile;
            return true;
        }
        set_err(err_buf, err_cap, "Usage: profile set <1-5> [--no-save]");
        return false;
    }

    if (strcmp(args[0], "dpi") == 0) {
        if (n == 3 && strcmp(args[1], "active") == 0) {
            if (!parse_int_range(args[2], 1, harpe_stage_count, &command->dpi_stage)) {
                set_err(err_buf, err_cap, "Invalid DPI stage (expected 1-4).");
                return false;
            }
            command->operation = op_set_dpi_active;
            return true;
        }
        if (n >= 2 && strcmp(args[1], "set") == 0) {
            return parse_dpi_write(2, n, args, command, err_buf, err_cap);
        }
        /* Legacy: rog-harpe-mac dpi STAGE DPI [--color RRGGBB] [--no-save] */
        return parse_dpi_write(1, n, args, command, err_buf, err_cap);
    }

    if (strcmp(args[0], "stage") == 0) {
        if (n == 2 && parse_int_range(args[1], 1, harpe_stage_count, &command->dpi_stage)) {
            command->operation = op_set_dpi_active;
            return true;
        }
        set_err(err_buf, err_cap, "Invalid stage number (expected 1-4).");
        return false;
    }

    if (strcmp(args[0], "rate") == 0) {
        int hz = -1;
        if (n == 2 && parse_int_range(args[1], k_rates[0], k_rates[harpe_rate_count - 1], &hz)) {
            command->rate_code = harpe_code_for_rate(hz);
            if (command->rate_code >= 0) {
                command->operation = op_set_rate;
                return true;
            }
        }
        set_err(err_buf, err_cap,
                "Invalid polling rate (expected 125/250/500/1000/2000/4000/8000).");
        return false;
    }

    if (strcmp(args[0], "power") == 0) {
        if (n == 3 && strcmp(args[1], "sleep") == 0) {
            if (!harpe_parse_power_off(args[2], &command->power_off)) {
                set_err(err_buf, err_cap,
                        "Invalid sleep timeout (expected 1|2|3|5|10|never).");
                return false;
            }
            command->operation = op_set_power_sleep;
            return true;
        }
        if (n == 3 && strcmp(args[1], "low-battery") == 0) {
            int pct = -1;
            if (!parse_int_range(args[2], 0, harpe_low_battery_max, &pct) ||
                !valid_low_battery(pct)) {
                set_err(err_buf, err_cap,
                        "Invalid low-battery warning (expected 0|10|20|30|40|50).");
                return false;
            }
            command->low_battery_warning = pct;
            command->operation = op_set_power_low_battery;
            return true;
        }
        set_err(err_buf, err_cap,
                "Usage: power sleep <1|2|3|5|10|never> | power low-battery <0|10|20|30|40|50>");
        return false;
    }

    if (strcmp(args[0], "angle") == 0) {
        if (n == 3 && strcmp(args[1], "snapping") == 0) {
            if (!harpe_parse_bool(args[2], &command->angle_snapping)) {
                set_err(err_buf, err_cap, "Invalid angle snapping value (expected on|off).");
                return false;
            }
            command->operation = op_set_angle_snapping;
            return true;
        }
        if (n == 3 && strcmp(args[1], "adjust") == 0) {
            if (!parse_int_range(args[2], harpe_angle_min, harpe_angle_max,
                                 &command->angle_degrees)) {
                set_err(err_buf, err_cap, "Invalid angle adjustment (expected -30..30).");
                return false;
            }
            command->operation = op_set_angle_adjust;
            return true;
        }
        set_err(err_buf, err_cap, "Usage: angle snapping <on|off> | angle adjust <-30..30>");
        return false;
    }

    if (strcmp(args[0], "lod") == 0) {
        if (n == 2 && harpe_parse_lod(args[1], &command->lod)) {
            command->operation = op_set_lod;
            return true;
        }
        set_err(err_buf, err_cap, "Invalid LOD value (expected low|high).");
        return false;
    }

    if (strcmp(args[0], "debounce") == 0) {
        if (n == 2 && harpe_parse_debounce_ms(args[1], &command->debounce)) {
            command->operation = op_set_debounce;
            return true;
        }
        set_err(err_buf, err_cap, "Invalid debounce value (expected 12|16|20|24|28|32 ms).");
        return false;
    }

    if (strcmp(args[0], "accel") == 0) {
        if (n == 2 && parse_int_range(args[1], 0, harpe_accel_max, &command->accel_value)) {
            command->operation = op_set_accel;
            return true;
        }
        set_err(err_buf, err_cap, "Invalid acceleration value (expected 0-9).");
        return false;
    }

    if (strcmp(args[0], "decel") == 0) {
        if (n == 2 && parse_int_range(args[1], 0, harpe_decel_max, &command->accel_value)) {
            command->operation = op_set_decel;
            return true;
        }
        set_err(err_buf, err_cap, "Invalid deceleration value (expected 0-9).");
        return false;
    }

    set_err(err_buf, err_cap, "Unknown command.");
    return false;
}

void harpe_format_hex(const Report *report, char *buf, size_t cap)
{
    if (!report || !buf || cap == 0)
        return;
    size_t pos = 0;
    for (int i = 0; i < harpe_report_size; ++i) {
        int written = snprintf(buf + pos, cap - pos, "%s%02x",
                               i == 0 ? "" : " ", report->bytes[i]);
        if (written < 0 || (size_t)written >= cap - pos) {
            buf[cap - 1] = '\0';
            return;
        }
        pos += (size_t)written;
    }
}

static void print_raw_line(FILE *out, const char *label, const Report *report)
{
    char hex[harpe_report_size * 3 + 1];
    harpe_format_hex(report, hex, sizeof(hex));
    fprintf(out, "Raw %s: %s\n", label, hex);
}

void harpe_print_rgb_status(FILE *out, const LightingSetting *rgb, bool show_raw)
{
    if (!rgb || !rgb->valid) {
        fputs("RGB (Scrollwheel): unavailable\n", out);
        return;
    }
    fprintf(out,
            "RGB (Scrollwheel): mode=%s, color=#%02X%02X%02X (%u, %u, %u), "
            "brightness=%d%%, speed=%s, random=%s, direction=%s\n",
            harpe_lighting_mode_name(rgb->mode),
            rgb->color.r, rgb->color.g, rgb->color.b,
            rgb->color.r, rgb->color.g, rgb->color.b,
            rgb->brightness,
            harpe_speed_name(rgb->speed),
            rgb->random_color ? "on" : "off",
            harpe_direction_name(rgb->direction));
    if (show_raw)
        print_raw_line(out, "rgb (12 03 00)", &rgb->raw);
}

void harpe_print_status(FILE *out, const MouseSettings *settings,
                        ConnectionMode mode, bool show_raw)
{
    fprintf(out, "ROG Harpe Ace Aim Lab Edition via %s\n", harpe_conn_mode_name(mode));

    if (settings->power.battery_valid) {
        fprintf(out, "Battery: %d%% (%s)\n",
                settings->power.battery_percent,
                settings->power.charging ? "charging" : "discharging");
    } else if (settings->power.sleeping) {
        fputs("Battery: unavailable (mouse appears asleep or disconnected)\n", out);
    } else {
        fputs("Battery: unavailable\n", out);
    }

    if (settings->power.power_valid) {
        fprintf(out, "Auto power off: %s\n",
                harpe_power_off_name(settings->power.power_off));
        fprintf(out, "Low battery warning: %d%%\n",
                settings->power.low_battery_warning);
    } else {
        fputs("Power settings: unavailable\n", out);
    }

    fprintf(out, "Onboard profile: %d\n", settings->profile);
    for (int i = 0; i < harpe_stage_count; ++i) {
        fprintf(out, "DPI stage %d: %5d", i + 1, settings->dpi[i]);
        if (settings->dpi_colors_valid) {
            fprintf(out, "  #%02X%02X%02X (%u, %u, %u)",
                    settings->dpi_color[i].r, settings->dpi_color[i].g,
                    settings->dpi_color[i].b,
                    settings->dpi_color[i].r, settings->dpi_color[i].g,
                    settings->dpi_color[i].b);
        }
        if (settings->active_stage == i + 1)
            fputs("  (active)", out);
        fputc('\n', out);
    }

    if (mode == conn_mode_omni) {
        const char *booster = "unknown";
        if (settings->booster == booster_active)
            booster = "active";
        else if (settings->booster == booster_inactive)
            booster = "inactive";
        fprintf(out, "Booster: %s\n", booster);
    }

    if (settings->rate_code >= 0) {
        fprintf(out, "Configured polling rate: %d Hz", harpe_rate_hz(settings->rate_code));
        if (settings->boosted_rate_code != settings->base_rate_code &&
            harpe_rate_hz(settings->base_rate_code) > 0 &&
            harpe_rate_hz(settings->boosted_rate_code) > 0) {
            fprintf(out, " (base: %d Hz, boosted: %d Hz)",
                    harpe_rate_hz(settings->base_rate_code),
                    harpe_rate_hz(settings->boosted_rate_code));
        }
        fputc('\n', out);
    } else {
        fputs("Configured polling rate: unknown\n", out);
    }

    fprintf(out, "Angle snapping: %s\n", settings->angle_snapping ? "on" : "off");
    fprintf(out, "Angle adjustment: %d deg\n", settings->angle_degrees);

    if (settings->lod_valid)
        fprintf(out, "Lift-off distance: %s\n", harpe_lod_name(settings->lod));
    else
        fputs("Lift-off distance: unsupported or unavailable\n", out);

    if (settings->debounce_valid)
        fprintf(out, "Debounce time: %s\n", harpe_debounce_name(settings->debounce_raw));
    else
        fputs("Debounce time: unsupported or unavailable\n", out);

    if (settings->accel_valid) {
        fprintf(out, "Acceleration: %d\n", settings->acceleration);
        fprintf(out, "Deceleration: %d\n", settings->deceleration);
    } else {
        fputs("Acceleration/Deceleration: unsupported or unavailable\n", out);
    }

    harpe_print_rgb_status(out, &settings->rgb, show_raw);

    if (show_raw) {
        print_raw_line(out, "profile (12 00 00)", &settings->raw_profile);
        print_raw_line(out, "config (12 04 00)", &settings->raw_config);
        print_raw_line(out, "dpi (12 04 02)", &settings->raw_dpi);
        if (settings->dpi_colors_valid)
            print_raw_line(out, "dpi colors (12 04 03)", &settings->raw_dpi_colors);
        if (settings->power.battery_valid || settings->power.sleeping)
            print_raw_line(out, "power (12 07)", &settings->raw_power);
        if (settings->lod_valid)
            print_raw_line(out, "lod (12 06)", &settings->raw_lod);
        if (settings->accel_valid)
            print_raw_line(out, "accel (12 04 01)", &settings->raw_accel);
    }
}
