#include "../harpe_protocol.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static void test_rate_helpers(void)
{
    assert(harpe_rate_hz(0) == 125);
    assert(harpe_rate_hz(1) == 250);
    assert(harpe_rate_hz(2) == 500);
    assert(harpe_rate_hz(3) == 1000);
    assert(harpe_rate_hz(4) == 2000);
    assert(harpe_rate_hz(5) == 4000);
    assert(harpe_rate_hz(6) == 8000);
    assert(harpe_rate_hz(-1) == -1);
    assert(harpe_rate_hz(7) == -1);

    assert(harpe_code_for_rate(125) == 0);
    assert(harpe_code_for_rate(1000) == 3);
    assert(harpe_code_for_rate(8000) == 6);
    assert(harpe_code_for_rate(3000) == -1);
    assert(harpe_code_for_rate(16000) == -1);
}

static void test_framing_and_errors(void)
{
    /* OMNI numbered framing (report ID 0x03) */
    Report req = harpe_build_read_rgb(harpe_omni_mouse_report_id);
    uint8_t wire[harpe_report_size];
    size_t wire_len = 0;
    assert(harpe_frame_outgoing(harpe_omni_mouse_report_id, &req, wire, sizeof(wire), &wire_len));
    assert(wire_len == harpe_report_size);
    assert(wire[0] == 0x03 && wire[1] == 0x12 && wire[2] == 0x03 && wire[3] == 0x00);

    Report unframed;
    assert(harpe_unframe_incoming(harpe_omni_mouse_report_id, wire, wire_len, &unframed));
    assert(memcmp(unframed.bytes, req.bytes, 4) == 0);

    /* Reject mismatched report ID on numbered incoming report */
    wire[0] = 0x01;
    assert(!harpe_unframe_incoming(harpe_omni_mouse_report_id, wire, wire_len, &unframed));

    /* Wired unnumbered framing (report ID 0x00): omit byte 0 on wire */
    Report wreq = harpe_build_read_power(harpe_wired_report_id);
    assert(harpe_frame_outgoing(harpe_wired_report_id, &wreq, wire, sizeof(wire), &wire_len));
    assert(wire_len == harpe_report_size);
    assert(wire[0] == 0x12 && wire[1] == 0x07);
    assert(harpe_unframe_incoming(harpe_wired_report_id, wire, wire_len, &unframed));
    assert(unframed.bytes[0] == 0x00 && unframed.bytes[1] == 0x12 && unframed.bytes[2] == 0x07);

    /* FF AA error detection (header and payload) */
    Report err_hdr = {{0x03, 0xff, 0xaa}};
    assert(harpe_is_error_report(&err_hdr));
    assert(!harpe_is_payload_error(&err_hdr));

    Report err_pay = {{0x03, 0x12, 0x03, 0x00, 0x00, 0xff, 0xaa}};
    assert(!harpe_is_error_report(&err_pay));
    assert(harpe_is_payload_error(&err_pay));

    Report empty = {{0x03, 0x00, 0x00, 0x00}};
    assert(harpe_is_empty_report(&empty));
    assert(!harpe_is_empty_report(&req));

    /* Header matching */
    Report resp = {{0x03, 0x12, 0x04, 0x02, 0x00, 0x07}};
    Report dpi_req = harpe_build_read_dpi(harpe_omni_mouse_report_id);
    assert(harpe_response_matches(&dpi_req, &resp, 4));
    Report cfg_req = harpe_build_read_config(harpe_omni_mouse_report_id);
    assert(!harpe_response_matches(&cfg_req, &resp, 4));
}

static void test_hex_and_enum_parsers(void)
{
    RgbColor c;
    assert(harpe_parse_hex_color("FF8000", &c) && c.r == 255 && c.g == 128 && c.b == 0);
    assert(harpe_parse_hex_color("#00aaff", &c) && c.r == 0 && c.g == 170 && c.b == 255);
    assert(!harpe_parse_hex_color("FFF", &c));
    assert(!harpe_parse_hex_color("12345G", &c));
    assert(!harpe_parse_hex_color("##112233", &c));
    assert(!harpe_parse_hex_color("", &c));

    PowerOffSetting po;
    assert(harpe_parse_power_off("1", &po) && po == power_off_1m);
    assert(harpe_parse_power_off("2", &po) && po == power_off_2m);
    assert(harpe_parse_power_off("3", &po) && po == power_off_3m);
    assert(harpe_parse_power_off("5", &po) && po == power_off_5m);
    assert(harpe_parse_power_off("10", &po) && po == power_off_10m);
    assert(harpe_parse_power_off("never", &po) && po == power_off_never);
    assert(harpe_parse_power_off("NEVER", &po) && po == power_off_never);
    assert(!harpe_parse_power_off("4", &po));
    assert(!harpe_parse_power_off("0", &po));
    assert(!harpe_parse_power_off("15", &po));

    LiftOffDistance lod;
    assert(harpe_parse_lod("low", &lod) && lod == lod_low);
    assert(harpe_parse_lod("HIGH", &lod) && lod == lod_high);
    assert(!harpe_parse_lod("medium", &lod));

    DebounceCode db;
    assert(harpe_parse_debounce_ms("12", &db) && db == debounce_ms12);
    assert(harpe_parse_debounce_ms("16", &db) && db == debounce_ms16);
    assert(harpe_parse_debounce_ms("32", &db) && db == debounce_ms32);
    assert(!harpe_parse_debounce_ms("0", &db));
    assert(!harpe_parse_debounce_ms("8", &db));
    assert(!harpe_parse_debounce_ms("14", &db));
    assert(!harpe_parse_debounce_ms("36", &db));

    assert(!harpe_debounce_is_standard(debounce_off));
    assert(!harpe_debounce_is_standard(debounce_ms8));
    assert(harpe_debounce_is_standard(debounce_ms12));
    assert(harpe_debounce_is_standard(debounce_ms32));

    AnimationSpeed spd;
    assert(harpe_parse_speed("slow", &spd) && spd == anim_slow && spd == 0x09);
    assert(harpe_parse_speed("medium", &spd) && spd == anim_medium && spd == 0x07);
    assert(harpe_parse_speed("fast", &spd) && spd == anim_fast && spd == 0x05);
    assert(!harpe_parse_speed("turbo", &spd));

    AnimationDirection dir;
    assert(harpe_parse_direction("cw", &dir) && dir == anim_cw);
    assert(harpe_parse_direction("clockwise", &dir) && dir == anim_cw);
    assert(harpe_parse_direction("ccw", &dir) && dir == anim_ccw);
    assert(harpe_parse_direction("CounterClockwise", &dir) && dir == anim_ccw);
    assert(!harpe_parse_direction("up", &dir));

    LightingMode lm;
    assert(harpe_parse_lighting_mode("cycle", &lm) && lm == light_color_cycle);
    assert(harpe_parse_lighting_mode("ColorCycle", &lm) && lm == light_color_cycle);
    assert(harpe_parse_lighting_mode("static", &lm) && lm == light_static);
    assert(harpe_parse_lighting_mode("breathing", &lm) && lm == light_breathing);
    assert(harpe_parse_lighting_mode("reactive", &lm) && lm == light_react);
    assert(harpe_parse_lighting_mode("react", &lm) && lm == light_react);
    assert(harpe_parse_lighting_mode("battery", &lm) && lm == light_battery_state);
    assert(harpe_parse_lighting_mode("off", &lm) && lm == light_off);
    assert(!harpe_parse_lighting_mode("rainbow", &lm));
    assert(!harpe_parse_lighting_mode("comet", &lm));

    bool b;
    assert(harpe_parse_bool("on", &b) && b);
    assert(harpe_parse_bool("OFF", &b) && !b);
    assert(!harpe_parse_bool("maybe", &b));
}

static void test_packet_builders_and_parsers(void)
{
    /* Paired list parsing (OMNI channel 0x03, Harpe Ace 0x1a94) */
    Report paired = {{0x01, 0xa0, 0x00, 0x01, 0x00, 0x94, 0x1a, 0x03, 0x05}};
    assert(harpe_parse_paired_list(&paired, harpe_wireless_pid, harpe_omni_mouse_report_id));
    assert(!harpe_parse_paired_list(&paired, 0x1b65, harpe_omni_mouse_report_id));
    paired.bytes[3] = 20; /* invalid count */
    assert(!harpe_parse_paired_list(&paired, harpe_wireless_pid, harpe_omni_mouse_report_id));

    /* Booster */
    Report boost = {{0x03, 0x7d, 0x20, 0x02, 0x00, 0x01}};
    assert(harpe_parse_booster(&boost) == booster_active);
    boost.bytes[5] = 0x00;
    assert(harpe_parse_booster(&boost) == booster_inactive);
    boost.bytes[5] = 0x09;
    assert(harpe_parse_booster(&boost) == booster_unknown);

    /* Profile (0-based on wire, 1-based in API) */
    Report prof_w = harpe_build_set_profile(0x03, 1);
    assert(prof_w.bytes[0] == 0x03 && prof_w.bytes[1] == 0x50 &&
           prof_w.bytes[2] == 0x02 && prof_w.bytes[3] == 0x00);
    prof_w = harpe_build_set_profile(0x00, 5);
    assert(prof_w.bytes[0] == 0x00 && prof_w.bytes[3] == 0x04);

    Report prof_r = {{0x03, 0x12, 0x00, 0x00}};
    prof_r.bytes[11] = 0; /* Profile 1 */
    prof_r.bytes[12] = 4; /* DPI stage 4 */
    int profile = 0, stage = 0;
    assert(harpe_parse_profile(&prof_r, &profile, &stage));
    assert(profile == 1 && stage == 4);

    /* Active DPI stage */
    Report stage_w = harpe_build_set_dpi_active(0x03, 4);
    assert(stage_w.bytes[1] == 0x51 && stage_w.bytes[2] == 0x31 &&
           stage_w.bytes[3] == 0x09 && stage_w.bytes[4] == 0x00 && stage_w.bytes[5] == 0x04);

    /* DPI read/write + colors (matches owner's G-Helper baseline!) */
    Report dpi_w;
    assert(harpe_build_set_dpi(0x03, 4, 3200, (RgbColor){255, 128, 0}, &dpi_w));
    /* enc = (3200 - 50) / 50 = 63 = 0x003f */
    assert(dpi_w.bytes[0] == 0x03 && dpi_w.bytes[1] == 0x51 && dpi_w.bytes[2] == 0x31 &&
           dpi_w.bytes[3] == 0x03 && dpi_w.bytes[4] == 0x00 &&
           dpi_w.bytes[5] == 0x3f && dpi_w.bytes[6] == 0x00 &&
           dpi_w.bytes[7] == 255 && dpi_w.bytes[8] == 128 && dpi_w.bytes[9] == 0);
    /* Min DPI 50 encodes as 0 */
    assert(harpe_build_set_dpi(0x00, 1, 50, (RgbColor){255, 0, 0}, &dpi_w));
    assert(dpi_w.bytes[5] == 0x00 && dpi_w.bytes[6] == 0x00);
    assert(!harpe_build_set_dpi(0x03, 5, 800, (RgbColor){0, 0, 0}, &dpi_w));
    assert(!harpe_build_set_dpi(0x03, 1, 825, (RgbColor){0, 0, 0}, &dpi_w));
    assert(!harpe_build_set_dpi(0x03, 1, 36050, (RgbColor){0, 0, 0}, &dpi_w));

    Report dpi_r = {{0x03, 0x12, 0x04, 0x02}};
    /* 400=7, 800=15, 1600=31, 3200=63 */
    dpi_r.bytes[5] = 7;
    dpi_r.bytes[9] = 15;
    dpi_r.bytes[13] = 31;
    dpi_r.bytes[17] = 63;
    int dpis[harpe_stage_count];
    assert(harpe_parse_dpi(&dpi_r, dpis));
    assert(dpis[0] == 400 && dpis[1] == 800 && dpis[2] == 1600 && dpis[3] == 3200);

    Report dpic_r = {{0x03, 0x12, 0x04, 0x03, 0x00,
                      255, 0, 0, 255, 0, 255, 0, 0, 255, 255, 128, 0}};
    RgbColor colors[harpe_stage_count];
    assert(harpe_parse_dpi_colors(&dpic_r, colors));
    assert(colors[0].r == 255 && colors[0].g == 0 && colors[0].b == 0);
    assert(colors[1].r == 255 && colors[1].g == 0 && colors[1].b == 255);
    assert(colors[2].r == 0 && colors[2].g == 0 && colors[2].b == 255);
    assert(colors[3].r == 255 && colors[3].g == 128 && colors[3].b == 0);

    /* Config register: polling rate + debounce + angle snapping + signed angle adjust */
    Report cfg_r = {{0x03, 0x12, 0x04, 0x00}};
    cfg_r.bytes[13] = (6 << 4) | 3; /* base 1000 Hz (3), boosted 8000 Hz (6) */
    cfg_r.bytes[15] = debounce_ms12;
    cfg_r.bytes[17] = 0x01;
    /* -15 deg = 0xFFF1 LE */
    cfg_r.bytes[19] = 0xf1;
    cfg_r.bytes[20] = 0xff;
    int base = 0, boosted = 0, eff = 0, angle = 0;
    bool snap = false;
    uint8_t db_raw = 0;
    assert(harpe_parse_config(&cfg_r, booster_inactive, &base, &boosted, &eff,
                              &snap, &angle, &db_raw));
    assert(base == 3 && boosted == 6 && eff == 3 && snap && angle == -15 && db_raw == debounce_ms12);
    assert(harpe_parse_config(&cfg_r, booster_active, &base, &boosted, &eff,
                              &snap, &angle, &db_raw));
    assert(eff == 6);

    Report ang_w;
    assert(harpe_build_set_angle_adjust(0x00, -30, &ang_w));
    assert(ang_w.bytes[1] == 0x51 && ang_w.bytes[2] == 0x31 && ang_w.bytes[3] == 0x0b &&
           ang_w.bytes[5] == 0xe2 && ang_w.bytes[6] == 0xff);
    assert(!harpe_build_set_angle_adjust(0x00, -31, &ang_w));
    assert(!harpe_build_set_angle_adjust(0x00, 31, &ang_w));

    /* Power register + Read-Modify-Write */
    Report pwr_r = {{0x03, 0x12, 0x07, 0x00, 0x00, 82, power_off_3m, 30, 0x00, 0x00, 0x00}};
    PowerStatus ps;
    assert(harpe_parse_power(&pwr_r, &ps));
    assert(ps.battery_valid && !ps.sleeping && ps.battery_percent == 82 && !ps.charging);
    assert(ps.power_valid && ps.power_off == power_off_3m && ps.low_battery_warning == 30);

    /* Change sleep only -> low battery warning must be preserved! */
    PowerStatus wanted_ps;
    assert(harpe_rmw_power(&ps, true, power_off_5m, false, 0, &wanted_ps));
    assert(wanted_ps.power_off == power_off_5m && wanted_ps.low_battery_warning == 30);
    Report pwr_w;
    assert(harpe_build_set_power(0x03, wanted_ps.power_off, wanted_ps.low_battery_warning, &pwr_w));
    assert(pwr_w.bytes[1] == 0x51 && pwr_w.bytes[2] == 0x37 &&
           pwr_w.bytes[5] == power_off_5m && pwr_w.bytes[7] == 30);

    /* Change low-battery only -> sleep must be preserved! */
    assert(harpe_rmw_power(&ps, false, power_off_1m, true, 20, &wanted_ps));
    assert(wanted_ps.power_off == power_off_3m && wanted_ps.low_battery_warning == 20);
    assert(!harpe_build_set_power(0x03, power_off_3m, 15, &pwr_w));

    /* Sleeping battery packet (0% and not charging) */
    pwr_r.bytes[5] = 0;
    pwr_r.bytes[10] = 0;
    assert(harpe_parse_power(&pwr_r, &ps));
    assert(ps.sleeping && !ps.battery_valid && !ps.power_valid);

    /* LOD */
    Report lod_r = {{0x03, 0x12, 0x06, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01}};
    LiftOffDistance lod;
    assert(harpe_parse_lod_report(&lod_r, &lod) && lod == lod_high);
    Report lod_w = harpe_build_set_lod(0x03, lod_low);
    assert(lod_w.bytes[1] == 0x51 && lod_w.bytes[2] == 0x35 &&
           lod_w.bytes[3] == 0xff && lod_w.bytes[4] == 0x00 &&
           lod_w.bytes[5] == 0xff && lod_w.bytes[6] == 0x00);

    /* Debounce */
    Report db_w;
    assert(harpe_build_set_debounce(0x00, debounce_ms16, &db_w));
    assert(db_w.bytes[1] == 0x51 && db_w.bytes[2] == 0x31 &&
           db_w.bytes[3] == 0x05 && db_w.bytes[5] == debounce_ms16);
    assert(!harpe_build_set_debounce(0x00, debounce_off, &db_w));
    assert(!harpe_build_set_debounce(0x00, debounce_ms8, &db_w));

    /* Accel / Decel */
    Report acc_r = {{0x00, 0x12, 0x04, 0x01, 0x00, 4, 0x00, 7}};
    int acc = -1, dec = -1;
    assert(harpe_parse_accel(&acc_r, &acc, &dec) && acc == 4 && dec == 7);
    Report acc_w;
    assert(harpe_build_set_accel(0x00, 9, &acc_w));
    assert(acc_w.bytes[3] == 0x07 && acc_w.bytes[5] == 9);
    assert(!harpe_build_set_accel(0x00, 10, &acc_w));
    assert(harpe_build_set_decel(0x00, 0, &acc_w));
    assert(acc_w.bytes[3] == 0x08 && acc_w.bytes[5] == 0);
    assert(!harpe_build_set_decel(0x00, -1, &acc_w));
}

static void test_rgb_protocol_and_rmw(void)
{
    /* Baseline from owner's log: ColorCycle, (0,0,0), 50%, Medium, Random=False, Clockwise */
    Report rgb_r = {{0x03, 0x12, 0x03, 0x00, 0x00,
                     light_color_cycle, 50, 0, 0, 0, 0x00, anim_cw, 0x00, anim_medium}};
    LightingSetting ls;
    assert(harpe_parse_rgb(&rgb_r, &ls));
    assert(ls.valid && ls.mode == light_color_cycle && ls.brightness == 50);
    assert(ls.color.r == 0 && ls.color.g == 0 && ls.color.b == 0);
    assert(ls.speed == anim_medium && !ls.random_color && ls.direction == anim_cw);

    /* Mode > 0x06 (including 0xF0) maps to Off */
    rgb_r.bytes[5] = 0xf0;
    assert(harpe_parse_rgb(&rgb_r, &ls) && ls.mode == light_off);
    rgb_r.bytes[5] = 0x20;
    assert(harpe_parse_rgb(&rgb_r, &ls) && ls.mode == light_off);

    /* Write packet matches G-Helper GetUpdateLightingModePacket byte-for-byte */
    LightingSetting out_ls = {
        .mode = light_color_cycle,
        .brightness = 50,
        .color = {0, 0, 0},
        .direction = anim_ccw,    /* unsupported for ColorCycle -> written as 0x00 */
        .random_color = true,     /* unsupported for ColorCycle -> written as 0x00 */
        .speed = anim_fast,       /* unsupported for ColorCycle -> written as 0x00 */
        .valid = true
    };
    Report rgb_w;
    assert(harpe_build_set_rgb(0x03, &out_ls, zone_scrollwheel, &rgb_w));
    assert(rgb_w.bytes[0] == 0x03 && rgb_w.bytes[1] == 0x51 && rgb_w.bytes[2] == 0x28 &&
           rgb_w.bytes[3] == zone_scrollwheel && rgb_w.bytes[4] == 0x00 &&
           rgb_w.bytes[5] == light_color_cycle && rgb_w.bytes[6] == 50 &&
           rgb_w.bytes[7] == 0 && rgb_w.bytes[8] == 0 && rgb_w.bytes[9] == 0 &&
           rgb_w.bytes[10] == 0x00 && rgb_w.bytes[11] == 0x00 && rgb_w.bytes[12] == 0x00);

    /* Unsupported mode rejected */
    out_ls.mode = light_rainbow;
    assert(!harpe_build_set_rgb(0x03, &out_ls, zone_scrollwheel, &rgb_w));

    /* RMW: rgb static FF0000 with omitted --brightness preserves current 50% */
    LightingSetting cur = {
        .mode = light_breathing,
        .brightness = 75,
        .color = {10, 20, 30},
        .speed = anim_medium,
        .direction = anim_cw,
        .valid = true
    };
    Command cmd = {
        .operation = op_rgb_set,
        .rgb_mode = light_static,
        .has_color = true,
        .color = {255, 0, 0},
        .has_brightness = false
    };
    LightingSetting wanted;
    assert(harpe_rmw_rgb(&cur, &cmd, &wanted));
    assert(wanted.mode == light_static && wanted.brightness == 75 &&
           wanted.color.r == 255 && wanted.color.g == 0 && wanted.color.b == 0);

    /* RMW: rgb cycle with omitted --brightness preserves 75% and clears color to 0,0,0 */
    Command cycle_cmd = {.operation = op_rgb_set, .rgb_mode = light_color_cycle};
    assert(harpe_rmw_rgb(&cur, &cycle_cmd, &wanted));
    assert(wanted.mode == light_color_cycle && wanted.brightness == 75 &&
           wanted.color.r == 0 && wanted.color.g == 0 && wanted.color.b == 0);
}

static void test_cli_parser(void)
{
    Command cmd;
    char err[128];

    /* Legacy commands remain 100% compatible */
    char *a1[] = {"rog-harpe-mac"};
    assert(harpe_parse_command(1, a1, &cmd, err, sizeof(err)) && cmd.operation == op_show_status);

    char *a2[] = {"rog-harpe-mac", "status", "--raw"};
    assert(harpe_parse_command(3, a2, &cmd, err, sizeof(err)) &&
           cmd.operation == op_show_status && cmd.show_raw);

    char *a3[] = {"rog-harpe-mac", "dpi", "4", "3200"};
    assert(harpe_parse_command(4, a3, &cmd, err, sizeof(err)) &&
           cmd.operation == op_set_dpi && cmd.dpi_stage == 4 && cmd.dpi_value == 3200 &&
           !cmd.has_color && !cmd.no_save);

    char *a4[] = {"rog-harpe-mac", "dpi", "set", "4", "3200", "--color", "FF8000", "--no-save"};
    assert(harpe_parse_command(8, a4, &cmd, err, sizeof(err)) &&
           cmd.operation == op_set_dpi && cmd.has_color && cmd.color.r == 255 &&
           cmd.color.g == 128 && cmd.color.b == 0 && cmd.no_save);

    char *a5[] = {"rog-harpe-mac", "stage", "2"};
    assert(harpe_parse_command(3, a5, &cmd, err, sizeof(err)) &&
           cmd.operation == op_set_dpi_active && cmd.dpi_stage == 2);

    char *a6[] = {"rog-harpe-mac", "dpi", "active", "3", "--no-save"};
    assert(harpe_parse_command(5, a6, &cmd, err, sizeof(err)) &&
           cmd.operation == op_set_dpi_active && cmd.dpi_stage == 3 && cmd.no_save);

    char *a7[] = {"rog-harpe-mac", "rate", "8000"};
    assert(harpe_parse_command(3, a7, &cmd, err, sizeof(err)) &&
           cmd.operation == op_set_rate && cmd.rate_code == 6);

    char *a8[] = {"rog-harpe-mac", "rgb", "status", "--raw"};
    assert(harpe_parse_command(4, a8, &cmd, err, sizeof(err)) &&
           cmd.operation == op_rgb_status && cmd.show_raw);

    char *a9[] = {"rog-harpe-mac", "rgb", "cycle", "--brightness", "50",
                  "--speed", "medium", "--direction", "cw", "--no-save"};
    assert(harpe_parse_command(10, a9, &cmd, err, sizeof(err)) &&
           cmd.operation == op_rgb_set && cmd.rgb_mode == light_color_cycle &&
           cmd.has_brightness && cmd.brightness == 50 && cmd.has_speed &&
           cmd.speed == anim_medium && cmd.has_direction && cmd.direction == anim_cw &&
           cmd.no_save);

    char *a10[] = {"rog-harpe-mac", "rgb", "static", "#00FFAA", "--brightness", "80"};
    assert(harpe_parse_command(6, a10, &cmd, err, sizeof(err)) &&
           cmd.operation == op_rgb_set && cmd.rgb_mode == light_static &&
           cmd.has_color && cmd.color.g == 255 && cmd.color.b == 170 &&
           cmd.has_brightness && cmd.brightness == 80);

    char *a11[] = {"rog-harpe-mac", "--mode", "wired", "power", "sleep", "never"};
    assert(harpe_parse_command(6, a11, &cmd, err, sizeof(err)) &&
           cmd.mode == conn_mode_wired && cmd.operation == op_set_power_sleep &&
           cmd.power_off == power_off_never);

    char *a12[] = {"rog-harpe-mac", "power", "low-battery", "30"};
    assert(harpe_parse_command(4, a12, &cmd, err, sizeof(err)) &&
           cmd.operation == op_set_power_low_battery && cmd.low_battery_warning == 30);

    char *a13[] = {"rog-harpe-mac", "angle", "snapping", "off"};
    assert(harpe_parse_command(4, a13, &cmd, err, sizeof(err)) &&
           cmd.operation == op_set_angle_snapping && !cmd.angle_snapping);

    char *a14[] = {"rog-harpe-mac", "angle", "adjust", "-15"};
    assert(harpe_parse_command(4, a14, &cmd, err, sizeof(err)) &&
           cmd.operation == op_set_angle_adjust && cmd.angle_degrees == -15);

    char *a15[] = {"rog-harpe-mac", "profile", "set", "1"};
    assert(harpe_parse_command(4, a15, &cmd, err, sizeof(err)) &&
           cmd.operation == op_set_profile && cmd.profile == 1);

    char *a16[] = {"rog-harpe-mac", "lod", "low"};
    assert(harpe_parse_command(3, a16, &cmd, err, sizeof(err)) &&
           cmd.operation == op_set_lod && cmd.lod == lod_low);

    char *a17[] = {"rog-harpe-mac", "debounce", "12"};
    assert(harpe_parse_command(3, a17, &cmd, err, sizeof(err)) &&
           cmd.operation == op_set_debounce && cmd.debounce == debounce_ms12);

    char *a18[] = {"rog-harpe-mac", "accel", "0"};
    assert(harpe_parse_command(3, a18, &cmd, err, sizeof(err)) &&
           cmd.operation == op_set_accel && cmd.accel_value == 0);

    char *a19[] = {"rog-harpe-mac", "decel", "9"};
    assert(harpe_parse_command(3, a19, &cmd, err, sizeof(err)) &&
           cmd.operation == op_set_decel && cmd.accel_value == 9);

    /* Invalid boundaries must be rejected */
    char *bad1[] = {"rog-harpe-mac", "dpi", "5", "4800"};
    assert(!harpe_parse_command(4, bad1, &cmd, err, sizeof(err)));
    char *bad2[] = {"rog-harpe-mac", "rate", "3000"};
    assert(!harpe_parse_command(3, bad2, &cmd, err, sizeof(err)));
    char *bad3[] = {"rog-harpe-mac", "rgb", "static"}; /* missing color */
    assert(!harpe_parse_command(3, bad3, &cmd, err, sizeof(err)));
    char *bad4[] = {"rog-harpe-mac", "rgb", "cycle", "--brightness", "101"};
    assert(!harpe_parse_command(5, bad4, &cmd, err, sizeof(err)));
    char *bad5[] = {"rog-harpe-mac", "profile", "set", "6"};
    assert(!harpe_parse_command(4, bad5, &cmd, err, sizeof(err)));
    char *bad6[] = {"rog-harpe-mac", "power", "sleep", "4"};
    assert(!harpe_parse_command(4, bad6, &cmd, err, sizeof(err)));
    char *bad7[] = {"rog-harpe-mac", "power", "low-battery", "15"};
    assert(!harpe_parse_command(4, bad7, &cmd, err, sizeof(err)));
    char *bad8[] = {"rog-harpe-mac", "angle", "adjust", "31"};
    assert(!harpe_parse_command(4, bad8, &cmd, err, sizeof(err)));
    char *bad9[] = {"rog-harpe-mac", "debounce", "4"};
    assert(!harpe_parse_command(3, bad9, &cmd, err, sizeof(err)));
    char *bad10[] = {"rog-harpe-mac", "accel", "10"};
    assert(!harpe_parse_command(3, bad10, &cmd, err, sizeof(err)));
    char *bad11[] = {"rog-harpe-mac", "status", "--no-save"};
    assert(!harpe_parse_command(3, bad11, &cmd, err, sizeof(err)));
    char *bad12[] = {"rog-harpe-mac", "rate", "1000", "--raw"};
    assert(!harpe_parse_command(4, bad12, &cmd, err, sizeof(err)));
    char *bad13[] = {"rog-harpe-mac", "rgb", "cycle", "--zone", "dock"};
    assert(!harpe_parse_command(5, bad13, &cmd, err, sizeof(err)));

    /* RGB write commands default to zone_all (0x03) and accept --zone and --raw */
    char *a20[] = {"rog-harpe-mac", "--mode", "omni", "rgb", "cycle",
                   "--brightness", "50", "--no-save", "--raw"};
    assert(harpe_parse_command(9, a20, &cmd, err, sizeof(err)) &&
           cmd.operation == op_rgb_set && cmd.rgb_mode == light_color_cycle &&
           !cmd.has_zone && cmd.rgb_zone == zone_all && cmd.show_raw && cmd.no_save);

    char *a21[] = {"rog-harpe-mac", "rgb", "cycle", "--zone", "scrollwheel", "--raw"};
    assert(harpe_parse_command(6, a21, &cmd, err, sizeof(err)) &&
           cmd.operation == op_rgb_set && cmd.has_zone &&
           cmd.rgb_zone == zone_scrollwheel && cmd.show_raw);

    char *a22[] = {"rog-harpe-mac", "rgb", "cycle", "--zone", "logo"};
    assert(harpe_parse_command(5, a22, &cmd, err, sizeof(err)) &&
           cmd.operation == op_rgb_set && cmd.has_zone && cmd.rgb_zone == zone_logo);
}

static void test_real_hardware_captures(void)
{
    /* Real Harpe Ace Aim Lab Edition (OMNI 0b05:1ace) Profile 5 captures */
    const Report p5_rgb = {{0x03, 0x12, 0x03, 0x00, 0x00,
                            0x01, 0x32, 0x00, 0xfc, 0xfe, 0x00, 0x00}};
    LightingSetting ls;
    assert(harpe_parse_rgb(&p5_rgb, &ls));
    assert(ls.valid && ls.mode == light_breathing && ls.brightness == 50 &&
           ls.color.r == 0x00 && ls.color.g == 0xfc && ls.color.b == 0xfe &&
           ls.speed == anim_medium && !ls.random_color && ls.direction == anim_cw);

    const Report p5_profile = {{0x03, 0x12, 0x00, 0x00, 0x00, 0x08, 0x00, 0x07,
                                0x00, 0x05, 0x07, 0x04, 0x03, 0xff, 0xff, 0x10,
                                0x00, 0x08, 0x00}};
    int profile = 0, stage = 0;
    assert(harpe_parse_profile(&p5_profile, &profile, &stage));
    assert(profile == 5 && stage == 3);

    const Report p5_config = {{0x03, 0x12, 0x04, 0x00, 0x00, 0xff, 0xff, 0xff,
                               0xff, 0xff, 0xff, 0xff, 0xff, 0x03, 0x00, 0x02, 0x00}};
    int base = 0, boosted = 0, eff = 0, angle = 0;
    bool snap = false;
    uint8_t db_raw = 0;
    assert(harpe_parse_config(&p5_config, booster_inactive, &base, &boosted,
                              &eff, &snap, &angle, &db_raw));
    assert(base == 3 && boosted == 3 && eff == 3 && harpe_rate_hz(eff) == 1000 &&
           db_raw == debounce_ms12 && !snap && angle == 0);

    const Report p5_dpi = {{0x03, 0x12, 0x04, 0x02, 0x00,
                            0x1f, 0x00, 0x1f, 0x00,
                            0x2f, 0x00, 0x2f, 0x00,
                            0x3f, 0x00, 0x3f, 0x00,
                            0x5f, 0x00, 0x5f, 0x00}};
    int dpis[harpe_stage_count];
    assert(harpe_parse_dpi(&p5_dpi, dpis));
    assert(dpis[0] == 1600 && dpis[1] == 2400 && dpis[2] == 3200 && dpis[3] == 4800);

    const Report p5_colors = {{0x03, 0x12, 0x04, 0x03, 0x00,
                               0xff, 0x00, 0x00,
                               0xff, 0x00, 0xff,
                               0x00, 0x00, 0xff,
                               0x00, 0xff, 0x00}};
    RgbColor colors[harpe_stage_count];
    assert(harpe_parse_dpi_colors(&p5_colors, colors));
    assert(colors[0].r == 0xff && colors[0].g == 0x00 && colors[0].b == 0x00);
    assert(colors[1].r == 0xff && colors[1].g == 0x00 && colors[1].b == 0xff);
    assert(colors[2].r == 0x00 && colors[2].g == 0x00 && colors[2].b == 0xff);
    assert(colors[3].r == 0x00 && colors[3].g == 0xff && colors[3].b == 0x00);

    const Report p5_power = {{0x03, 0x12, 0x07, 0x00, 0x00, 0x26, 0x02, 0x14, 0xc4, 0x0e}};
    PowerStatus ps;
    assert(harpe_parse_power(&p5_power, &ps));
    assert(ps.battery_valid && !ps.sleeping && ps.battery_percent == 38 &&
           !ps.charging && ps.power_valid && ps.power_off == power_off_3m &&
           ps.low_battery_warning == 20);

    const Report p5_lod = {{0x03, 0x12, 0x06, 0x00, 0x00, 0x00, 0xff, 0xff}};
    LiftOffDistance lod;
    assert(harpe_parse_lod_report(&p5_lod, &lod) && lod == lod_low);

    const Report p5_accel = {{0x03, 0x12, 0x04, 0x01, 0x00, 0x00, 0x00}};
    int acc = -1, dec = -1;
    assert(harpe_parse_accel(&p5_accel, &acc, &dec) && acc == 0 && dec == 0);

    /* Profile 1 post-cycle capture: firmware retained previous static FF0000 bytes */
    const Report p1_rgb_after_cycle = {{0x03, 0x12, 0x03, 0x00, 0x00,
                                        0x02, 0x32, 0xff, 0x00, 0x00, 0x00, 0x00, 0x00}};
    assert(harpe_parse_rgb(&p1_rgb_after_cycle, &ls));
    assert(ls.valid && ls.mode == light_color_cycle && ls.brightness == 50 &&
           ls.color.r == 0xff && ls.color.g == 0x00 && ls.color.b == 0x00);

    /* Regression: ColorCycle write uses zone_all (0x03) per G-Helper & OpenRGB,
     * clears RGB to 00 00 00, and zeros unsupported dir/rnd/spd bytes. */
    LightingSetting cur_static = {
        .mode = light_static,
        .brightness = 50,
        .color = {0xff, 0x00, 0x00},
        .valid = true
    };
    Command cycle_cmd;
    char err[128];
    char *argv[] = {"rog-harpe-mac", "--mode", "omni", "rgb", "cycle", "--brightness", "50"};
    assert(harpe_parse_command(7, argv, &cycle_cmd, err, sizeof(err)));
    LightingSetting wanted;
    assert(harpe_rmw_rgb(&cur_static, &cycle_cmd, &wanted));
    assert(wanted.mode == light_color_cycle && wanted.brightness == 50 &&
           wanted.color.r == 0 && wanted.color.g == 0 && wanted.color.b == 0);
    Report tx;
    assert(harpe_build_set_rgb(harpe_omni_mouse_report_id, &wanted,
                               cycle_cmd.rgb_zone, &tx));
    const uint8_t expected[13] = {
        0x03, 0x51, 0x28, 0x03, 0x00, 0x02, 0x32,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00
    };
    assert(memcmp(tx.bytes, expected, sizeof(expected)) == 0);
    /* Readback still matches even when firmware retains previous static RGB bytes. */
    assert(harpe_rgb_matches(&ls, &wanted));
}

int main(void)
{
    test_rate_helpers();
    test_framing_and_errors();
    test_hex_and_enum_parsers();
    test_packet_builders_and_parsers();
    test_rgb_protocol_and_rmw();
    test_cli_parser();
    test_real_hardware_captures();
    puts("All protocol and CLI unit tests passed.");
    return 0;
}
