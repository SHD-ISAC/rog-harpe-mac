/*
 * ROG Harpe Ace Aim Lab Edition (OMNI 0b05:1ace / Wired 0b05:1a92) on macOS.
 *
 * Build:
 *   clang -std=c17 -O2 -Wall -Wextra -Wpedantic rog-harpe-mac.c harpe_protocol.c \
 *     -framework IOKit -framework CoreFoundation -o rog-harpe-mac
 *
 * Protocol references (independent implementation):
 * https://github.com/seerge/g-helper/blob/main/app/Peripherals/Mouse/AsusMouse.cs
 * https://github.com/seerge/g-helper/blob/main/app/Peripherals/Mouse/Models/HarpeAceAimLab.cs
 * https://github.com/dvalfrid/rigstats/blob/main/docs/control-architecture.md
 */

#include "harpe_protocol.h"

#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOReturn.h>
#include <IOKit/hid/IOHIDLib.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef enum {
    reply_pending = 0,
    reply_ok,
    reply_error,
    reply_empty,
    reply_failed,
    reply_timed_out
} Reply;

typedef struct {
    IOHIDManagerRef manager;
    IOHIDDeviceRef handle;
    ConnectionMode mode;
    uint8_t mouse_report_id;
    Report input;
    Report response;
    Report request;
    size_t header_length;
    Reply reply;
    bool waiting;
    bool trace_raw;
} Connection;

typedef struct {
    IOHIDDeviceRef preferred;
    size_t preferred_count;
    IOHIDDeviceRef fallback;
    size_t fallback_count;
    bool allow_vendor_fallback;
} DeviceMatch;

static int device_number(IOHIDDeviceRef device, CFStringRef key)
{
    CFTypeRef property = IOHIDDeviceGetProperty(device, key);
    int value = -1;
    if (property && CFGetTypeID(property) == CFNumberGetTypeID())
        CFNumberGetValue((CFNumberRef)property, kCFNumberIntType, &value);
    return value;
}

static void match_vendor_interface(const void *value, void *context)
{
    IOHIDDeviceRef device = (IOHIDDeviceRef)value;
    DeviceMatch *match = context;
    int page = device_number(device, CFSTR(kIOHIDPrimaryUsagePageKey));
    int usage = device_number(device, CFSTR(kIOHIDPrimaryUsageKey));
    int max_in = device_number(device, CFSTR(kIOHIDMaxInputReportSizeKey));
    int max_out = device_number(device, CFSTR(kIOHIDMaxOutputReportSizeKey));
    if (max_in != harpe_report_size || max_out != harpe_report_size)
        return;
    if (page == harpe_vendor_page && usage == 1) {
        match->preferred = device;
        ++match->preferred_count;
    } else if (match->allow_vendor_fallback && page >= 0xff00) {
        match->fallback = device;
        ++match->fallback_count;
    }
}

static bool find_hid_device(int pid, bool allow_vendor_fallback,
                            IOHIDManagerRef *manager_out,
                            IOHIDDeviceRef *device_out,
                            size_t *count_out)
{
    *manager_out = NULL;
    *device_out = NULL;
    *count_out = 0;

    IOHIDManagerRef manager = IOHIDManagerCreate(kCFAllocatorDefault, kIOHIDOptionsTypeNone);
    if (!manager)
        return false;

    int vid = harpe_vendor_id;
    const void *keys[] = {CFSTR(kIOHIDVendorIDKey), CFSTR(kIOHIDProductIDKey)};
    CFNumberRef vendor = CFNumberCreate(kCFAllocatorDefault, kCFNumberIntType, &vid);
    CFNumberRef product = CFNumberCreate(kCFAllocatorDefault, kCFNumberIntType, &pid);
    const void *values[] = {vendor, product};
    CFDictionaryRef criteria = NULL;
    if (vendor && product) {
        criteria = CFDictionaryCreate(kCFAllocatorDefault, keys, values, 2,
                                      &kCFTypeDictionaryKeyCallBacks,
                                      &kCFTypeDictionaryValueCallBacks);
    }

    DeviceMatch match = {.allow_vendor_fallback = allow_vendor_fallback};
    if (criteria) {
        IOHIDManagerSetDeviceMatching(manager, criteria);
        CFSetRef devices = IOHIDManagerCopyDevices(manager);
        if (devices) {
            CFSetApplyFunction(devices, match_vendor_interface, &match);
            if (match.preferred_count == 1) {
                CFRetain(match.preferred);
                *device_out = match.preferred;
                *count_out = 1;
            } else if (match.preferred_count == 0 && match.fallback_count == 1) {
                CFRetain(match.fallback);
                *device_out = match.fallback;
                *count_out = 1;
            } else {
                *count_out = match.preferred_count > 0 ? match.preferred_count
                                                       : match.fallback_count;
            }
            CFRelease(devices);
        }
        CFRelease(criteria);
    }
    if (vendor)
        CFRelease(vendor);
    if (product)
        CFRelease(product);

    if (*count_out == 1 && *device_out != NULL) {
        *manager_out = manager;
        return true;
    }
    CFRelease(manager);
    return false;
}

static bool find_device(Connection *connection, ConnectionMode requested)
{
    size_t wired_count = 0;
    size_t omni_count = 0;

    if (requested == conn_mode_wired || requested == conn_mode_auto) {
        if (find_hid_device(harpe_wired_pid, true,
                            &connection->manager, &connection->handle, &wired_count)) {
            connection->mode = conn_mode_wired;
            connection->mouse_report_id = harpe_wired_report_id;
            return true;
        }
        if (requested == conn_mode_wired) {
            fprintf(stderr,
                    "Expected one wired Harpe Ace Aim Lab Edition interface (0b05:1a92), found %zu.\n",
                    wired_count);
            return false;
        }
    }

    if (requested == conn_mode_omni || requested == conn_mode_auto) {
        if (find_hid_device(harpe_omni_pid, false,
                            &connection->manager, &connection->handle, &omni_count)) {
            connection->mode = conn_mode_omni;
            connection->mouse_report_id = harpe_omni_mouse_report_id;
            return true;
        }
        if (requested == conn_mode_omni) {
            fprintf(stderr,
                    "Expected one ROG OMNI configuration interface (0b05:1ace), found %zu.\n",
                    omni_count);
            return false;
        }
    }

    fprintf(stderr,
            "No compatible Harpe Ace Aim Lab Edition interface found "
            "(wired 0b05:1a92: %zu, OMNI 0b05:1ace: %zu).\n",
            wired_count, omni_count);
    return false;
}

static void receive_report(void *context, IOReturn result, void *sender,
                           IOHIDReportType type, uint32_t id, uint8_t *data, CFIndex length)
{
    (void)sender;
    Connection *connection = context;
    if (!connection->waiting || result != kIOReturnSuccess || type != kIOHIDReportTypeInput ||
        id != connection->request.bytes[0] || length <= 0)
        return;

    Report canonical;
    if (!harpe_unframe_incoming(connection->request.bytes[0], data, (size_t)length, &canonical))
        return;

    if (harpe_is_error_report(&canonical)) {
        connection->response = canonical;
        connection->reply = reply_error;
    } else if (harpe_is_empty_report(&canonical)) {
        connection->response = canonical;
        connection->reply = reply_empty;
    } else if (harpe_response_matches(&connection->request, &canonical,
                                      connection->header_length)) {
        connection->response = canonical;
        if (harpe_is_payload_error(&canonical)) {
            connection->reply = reply_error;
        } else {
            connection->reply = reply_ok;
        }
    }
    if (connection->reply != reply_pending) {
        connection->waiting = false;
        CFRunLoopStop(CFRunLoopGetCurrent());
    }
}

static bool connect_device(Connection *connection, ConnectionMode requested)
{
    if (!find_device(connection, requested))
        return false;
    IOReturn error = IOHIDDeviceOpen(connection->handle, kIOHIDOptionsTypeNone);
    if (error != kIOReturnSuccess) {
        fprintf(stderr, "Could not open %s interface (IOKit 0x%08x).\n",
                harpe_conn_mode_name(connection->mode), (unsigned int)error);
        if (error == kIOReturnNotPermitted) {
            fputs("If macOS blocked the terminal, allow it in Privacy & Security > Input Monitoring "
                  "and reopen the terminal.\n", stderr);
        }
        CFRelease(connection->handle);
        CFRelease(connection->manager);
        return false;
    }
    IOHIDDeviceRegisterInputReportCallback(connection->handle, connection->input.bytes,
                                           harpe_report_size, receive_report, connection);
    IOHIDDeviceScheduleWithRunLoop(connection->handle, CFRunLoopGetCurrent(), kCFRunLoopDefaultMode);
    return true;
}

static void close_device(Connection *connection)
{
    IOHIDDeviceUnscheduleFromRunLoop(connection->handle, CFRunLoopGetCurrent(), kCFRunLoopDefaultMode);
    IOHIDDeviceClose(connection->handle, kIOHIDOptionsTypeNone);
    CFRelease(connection->handle);
    CFRelease(connection->manager);
}

static Reply exchange(Connection *connection, Report request, size_t header_length)
{
    uint8_t wire[harpe_report_size];
    size_t wire_len = 0;
    if (!harpe_frame_outgoing(request.bytes[0], &request, wire, sizeof(wire), &wire_len))
        return reply_failed;

    if (connection->trace_raw) {
        char tx_hex[harpe_report_size * 3 + 1];
        harpe_format_hex(&request, tx_hex, sizeof(tx_hex));
        fprintf(stderr, "TX: %s\n", tx_hex);
    }

    connection->request = request;
    connection->header_length = header_length;
    connection->reply = reply_pending;
    connection->waiting = true;
    IOReturn error = IOHIDDeviceSetReport(connection->handle, kIOHIDReportTypeOutput,
                                          request.bytes[0], wire, (CFIndex)wire_len);
    if (error == kIOReturnSuccess) {
        CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.75, false);
    } else {
        fprintf(stderr, "Could not send HID report (IOKit 0x%08x).\n", (unsigned int)error);
        connection->reply = reply_failed;
    }
    connection->waiting = false;
    if (connection->trace_raw &&
        (connection->reply == reply_ok || connection->reply == reply_error ||
         connection->reply == reply_empty)) {
        char rx_hex[harpe_report_size * 3 + 1];
        harpe_format_hex(&connection->response, rx_hex, sizeof(rx_hex));
        fprintf(stderr, "RX: %s\n", rx_hex);
    }
    if (connection->reply == reply_pending)
        return reply_timed_out;
    return connection->reply;
}

static Reply query_reply(Connection *connection, Report request, size_t header_length,
                         Report *response)
{
    Reply result = exchange(connection, request, header_length);
    if (result == reply_timed_out)
        result = exchange(connection, request, header_length);
    if (result == reply_ok && response)
        *response = connection->response;
    return result;
}

static bool identify_device(Connection *connection)
{
    if (connection->mode == conn_mode_wired)
        return true;

    Report paired;
    Reply r = query_reply(connection, harpe_build_paired_list_query(), 3, &paired);
    if (r != reply_ok) {
        fputs("The OMNI receiver did not return its paired devices.\n", stderr);
        return false;
    }
    if (!harpe_parse_paired_list(&paired, harpe_wireless_pid, harpe_omni_mouse_report_id)) {
        fputs("The receiver did not identify a Harpe Ace Aim Lab Edition (0x1a94) on its mouse channel.\n",
              stderr);
        return false;
    }
    return true;
}

static BoosterState get_booster(Connection *connection)
{
    if (connection->mode != conn_mode_omni)
        return booster_inactive;
    Report report;
    if (query_reply(connection, harpe_build_booster_query(), 3, &report) != reply_ok)
        return booster_unknown;
    return harpe_parse_booster(&report);
}

static void explain_mouse_error(const Connection *connection, const char *feature, Reply r)
{
    if (r == reply_error) {
        if (connection->mode == conn_mode_omni) {
            fprintf(stderr,
                    "%s: mouse returned error (FF AA) — the mouse may be asleep/disconnected, "
                    "or the command is unsupported over OMNI.\n",
                    feature);
        } else {
            fprintf(stderr,
                    "%s: mouse returned error (FF AA) — command rejected or unsupported by firmware.\n",
                    feature);
        }
    } else if (r == reply_empty) {
        fprintf(stderr,
                "%s: mouse returned an empty report (mouse may be asleep or disconnected).\n",
                feature);
    } else if (r == reply_timed_out) {
        fprintf(stderr, "%s: timed out waiting for mouse response. Wake the mouse and retry.\n",
                feature);
    } else {
        fprintf(stderr, "%s: HID exchange failed.\n", feature);
    }
}

static bool read_rgb_setting(Connection *connection, LightingSetting *out)
{
    memset(out, 0, sizeof(*out));
    Report raw;
    Reply r = query_reply(connection, harpe_build_read_rgb(connection->mouse_report_id), 3, &raw);
    if (r != reply_ok) {
        out->valid = false;
        return false;
    }
    return harpe_parse_rgb(&raw, out);
}

static bool read_all_settings(Connection *connection, BoosterState booster,
                              MouseSettings *settings)
{
    memset(settings, 0, sizeof(*settings));
    settings->booster = booster;
    uint8_t rid = connection->mouse_report_id;

    Reply r = query_reply(connection, harpe_build_read_profile(rid), 4, &settings->raw_profile);
    if (r != reply_ok) {
        explain_mouse_error(connection, "Profile", r);
        return false;
    }
    if (!harpe_parse_profile(&settings->raw_profile, &settings->profile, &settings->active_stage)) {
        fputs("The mouse returned an unrecognized profile or stage number.\n", stderr);
        return false;
    }

    r = query_reply(connection, harpe_build_read_config(rid), 4, &settings->raw_config);
    if (r != reply_ok) {
        explain_mouse_error(connection, "Config", r);
        return false;
    }
    if (!harpe_parse_config(&settings->raw_config, booster,
                            &settings->base_rate_code, &settings->boosted_rate_code,
                            &settings->rate_code, &settings->angle_snapping,
                            &settings->angle_degrees, &settings->debounce_raw)) {
        fputs("The mouse returned an unrecognized configuration report.\n", stderr);
        return false;
    }
    settings->debounce_valid = true;

    r = query_reply(connection, harpe_build_read_dpi(rid), 4, &settings->raw_dpi);
    if (r != reply_ok) {
        explain_mouse_error(connection, "DPI", r);
        return false;
    }
    if (!harpe_parse_dpi(&settings->raw_dpi, settings->dpi)) {
        fputs("The mouse returned an unrecognized DPI value.\n", stderr);
        return false;
    }

    /* Optional sections: degrade gracefully on FF AA / unsupported / timeout. */
    if (query_reply(connection, harpe_build_read_dpi_colors(rid), 4, &settings->raw_dpi_colors) == reply_ok) {
        settings->dpi_colors_valid = harpe_parse_dpi_colors(&settings->raw_dpi_colors,
                                                            settings->dpi_color);
    }

    if (query_reply(connection, harpe_build_read_power(rid), 3, &settings->raw_power) == reply_ok) {
        harpe_parse_power(&settings->raw_power, &settings->power);
    }

    if (query_reply(connection, harpe_build_read_lod(rid), 3, &settings->raw_lod) == reply_ok) {
        settings->lod_valid = harpe_parse_lod_report(&settings->raw_lod, &settings->lod);
    }

    if (query_reply(connection, harpe_build_read_accel(rid), 4, &settings->raw_accel) == reply_ok) {
        settings->accel_valid = harpe_parse_accel(&settings->raw_accel,
                                                  &settings->acceleration,
                                                  &settings->deceleration);
    }

    read_rgb_setting(connection, &settings->rgb);
    return true;
}

static bool flush_onboard(Connection *connection)
{
    Report save = harpe_build_save_packet(connection->mouse_report_id);
    Reply saved = exchange(connection, save, 3);
    if (saved == reply_timed_out)
        saved = exchange(connection, save, 3);
    if (saved != reply_ok) {
        explain_mouse_error(connection, "Save to onboard flash (50 03)", saved);
        return false;
    }
    return true;
}

static bool send_write(Connection *connection, const char *label, Report write,
                       bool suggest_wired_on_error)
{
    Reply r = exchange(connection, write, 3);
    if (r == reply_error) {
        explain_mouse_error(connection, label, r);
        if (suggest_wired_on_error && connection->mode == conn_mode_omni) {
            fputs("Hint: retry this setting with the mouse connected via USB cable (--mode wired).\n",
                  stderr);
        }
        return false;
    }
    if (r == reply_failed || r == reply_empty) {
        explain_mouse_error(connection, label, r);
        return false;
    }
    return true;
}

static bool run_rgb_status(Connection *connection, bool show_raw)
{
    LightingSetting rgb;
    Report raw;
    Reply r = query_reply(connection, harpe_build_read_rgb(connection->mouse_report_id), 3, &raw);
    if (r != reply_ok) {
        explain_mouse_error(connection, "RGB status", r);
        return false;
    }
    if (!harpe_parse_rgb(&raw, &rgb)) {
        fputs("Failed to parse RGB status report.\n", stderr);
        return false;
    }
    harpe_print_rgb_status(stdout, &rgb, show_raw);
    return true;
}

static void warn_ignored_rgb_fields(const Command *cmd)
{
    if (cmd->has_speed && !harpe_lighting_supports_speed(cmd->rgb_mode)) {
        fprintf(stderr,
                "Note: G-Helper's Harpe Ace protocol writes 0x00 for --speed in %s mode.\n",
                harpe_lighting_mode_name(cmd->rgb_mode));
    }
    if (cmd->has_direction && !harpe_lighting_supports_direction(cmd->rgb_mode)) {
        fprintf(stderr,
                "Note: G-Helper's Harpe Ace protocol writes 0x00 for --direction in %s mode.\n",
                harpe_lighting_mode_name(cmd->rgb_mode));
    }
    if (cmd->has_random && cmd->random_color && !harpe_lighting_supports_random(cmd->rgb_mode)) {
        fprintf(stderr,
                "Note: G-Helper's Harpe Ace protocol writes 0x00 for --random in %s mode.\n",
                harpe_lighting_mode_name(cmd->rgb_mode));
    }
}

static bool run_rgb_set(Connection *connection, const Command *cmd)
{
    uint8_t rid = connection->mouse_report_id;
    LightingZone zone = cmd->has_zone ? cmd->rgb_zone : zone_all;
    bool prev_trace = connection->trace_raw;
    connection->trace_raw = cmd->show_raw;

    LightingSetting current = {0};
    read_rgb_setting(connection, &current);

    LightingSetting wanted;
    if (!harpe_rmw_rgb(&current, cmd, &wanted)) {
        connection->trace_raw = prev_trace;
        fputs("Invalid RGB setting parameters.\n", stderr);
        return false;
    }
    warn_ignored_rgb_fields(cmd);

    /*
     * Always emit 51 28 (and 50 03 unless --no-save) even when 12 03 00 already
     * reports the same mode/brightness so an LED animation stuck in a prior
     * state (e.g. Static -> ColorCycle) can be explicitly re-triggered.
     */
    Report write;
    if (!harpe_build_set_rgb(rid, &wanted, zone, &write)) {
        connection->trace_raw = prev_trace;
        fputs("Failed to build RGB write packet.\n", stderr);
        return false;
    }
    if (!send_write(connection, "RGB write", write, false)) {
        connection->trace_raw = prev_trace;
        return false;
    }

    LightingSetting check;
    if (!read_rgb_setting(connection, &check) || !harpe_rgb_matches(&check, &wanted)) {
        connection->trace_raw = prev_trace;
        fputs("RGB change did not verify on readback. Run 'rgb status --raw' to inspect.\n",
              stderr);
        return false;
    }

    if (!cmd->no_save) {
        if (!flush_onboard(connection)) {
            connection->trace_raw = prev_trace;
            return false;
        }
        if (!read_rgb_setting(connection, &check) || !harpe_rgb_matches(&check, &wanted)) {
            connection->trace_raw = prev_trace;
            fputs("Could not verify saved RGB settings. Run 'rgb status --raw' to inspect.\n",
                  stderr);
            return false;
        }
    } else {
        fputs("Applied live (--no-save); onboard flash was not updated.\n", stderr);
        if (wanted.mode != light_static && wanted.mode != light_off) {
            fputs("Note: G-Helper and libratbag always follow 51 28 with 50 03. "
                  "If an animated effect does not visibly restart with --no-save, "
                  "re-run without --no-save.\n", stderr);
        }
    }

    if (!harpe_lighting_supports_color(wanted.mode) &&
        (check.color.r != 0 || check.color.g != 0 || check.color.b != 0)) {
        fprintf(stderr,
                "Note: 12 03 00 retained previous RGB bytes (#%02X%02X%02X); "
                "Harpe Ace firmware may keep the last static color register in %s mode.\n",
                check.color.r, check.color.g, check.color.b,
                harpe_lighting_mode_name(wanted.mode));
    }

    connection->trace_raw = prev_trace;
    harpe_print_rgb_status(stdout, &check, cmd->show_raw);
    return true;
}

static bool run_power_change(Connection *connection, const Command *cmd)
{
    uint8_t rid = connection->mouse_report_id;
    Report raw_power;
    Reply r = query_reply(connection, harpe_build_read_power(rid), 3, &raw_power);
    if (r != reply_ok) {
        explain_mouse_error(connection, "Power settings read", r);
        return false;
    }
    PowerStatus current;
    if (!harpe_parse_power(&raw_power, &current) || !current.power_valid) {
        fputs("Power settings could not be read (mouse may be asleep or disconnected).\n", stderr);
        return false;
    }

    PowerStatus wanted;
    bool set_sleep = (cmd->operation == op_set_power_sleep);
    bool set_low = (cmd->operation == op_set_power_low_battery);
    if (!harpe_rmw_power(&current, set_sleep, cmd->power_off,
                         set_low, cmd->low_battery_warning, &wanted)) {
        fputs("Invalid power settings value.\n", stderr);
        return false;
    }

    if (current.power_off == wanted.power_off &&
        current.low_battery_warning == wanted.low_battery_warning) {
        printf("Auto power off: %s\nLow battery warning: %d%%\n",
               harpe_power_off_name(current.power_off), current.low_battery_warning);
        return true;
    }

    Report write;
    if (!harpe_build_set_power(rid, wanted.power_off, wanted.low_battery_warning, &write)) {
        fputs("Failed to build power settings packet.\n", stderr);
        return false;
    }
    if (!send_write(connection, "Power settings write", write, false))
        return false;

    PowerStatus check;
    if (query_reply(connection, harpe_build_read_power(rid), 3, &raw_power) != reply_ok ||
        !harpe_parse_power(&raw_power, &check) || !check.power_valid ||
        check.power_off != wanted.power_off ||
        check.low_battery_warning != wanted.low_battery_warning) {
        fputs("Power settings change did not verify. Run 'status' to check.\n", stderr);
        return false;
    }

    if (!cmd->no_save) {
        if (!flush_onboard(connection))
            return false;
        if (query_reply(connection, harpe_build_read_power(rid), 3, &raw_power) != reply_ok ||
            !harpe_parse_power(&raw_power, &check) ||
            check.power_off != wanted.power_off ||
            check.low_battery_warning != wanted.low_battery_warning) {
            fputs("Could not verify saved power settings. Run 'status' to check.\n", stderr);
            return false;
        }
    } else {
        fputs("Applied live (--no-save); onboard flash was not updated.\n", stderr);
    }

    printf("Auto power off: %s\nLow battery warning: %d%%\n",
           harpe_power_off_name(check.power_off), check.low_battery_warning);
    return true;
}

static bool settings_field_matches(const MouseSettings *actual, const MouseSettings *wanted,
                                   Operation op, int dpi_stage)
{
    switch (op) {
    case op_set_profile:
        return actual->profile == wanted->profile;
    case op_set_dpi_active:
        return actual->active_stage == wanted->active_stage;
    case op_set_dpi: {
        int i = dpi_stage - 1;
        if (actual->dpi[i] != wanted->dpi[i])
            return false;
        if (wanted->dpi_colors_valid && actual->dpi_colors_valid) {
            return actual->dpi_color[i].r == wanted->dpi_color[i].r &&
                   actual->dpi_color[i].g == wanted->dpi_color[i].g &&
                   actual->dpi_color[i].b == wanted->dpi_color[i].b;
        }
        return true;
    }
    case op_set_rate:
        return actual->rate_code == wanted->rate_code;
    case op_set_angle_snapping:
        return actual->angle_snapping == wanted->angle_snapping;
    case op_set_angle_adjust:
        return actual->angle_degrees == wanted->angle_degrees;
    case op_set_lod:
        return actual->lod_valid && actual->lod == wanted->lod;
    case op_set_debounce:
        return actual->debounce_valid && actual->debounce_raw == wanted->debounce_raw;
    case op_set_accel:
        return actual->accel_valid && actual->acceleration == wanted->acceleration;
    case op_set_decel:
        return actual->accel_valid && actual->deceleration == wanted->deceleration;
    default:
        return false;
    }
}

static bool run_settings_change(Connection *connection, const Command *cmd,
                                const MouseSettings *before)
{
    uint8_t rid = connection->mouse_report_id;
    MouseSettings wanted = *before;
    Report write;
    const char *label = "Setting write";
    bool suggest_wired = false;

    switch (cmd->operation) {
    case op_set_profile:
        label = "Profile switch";
        write = harpe_build_set_profile(rid, cmd->profile);
        wanted.profile = cmd->profile;
        break;
    case op_set_dpi_active:
        label = "Active DPI stage";
        write = harpe_build_set_dpi_active(rid, cmd->dpi_stage);
        wanted.active_stage = cmd->dpi_stage;
        break;
    case op_set_dpi: {
        label = "DPI stage write";
        int idx = cmd->dpi_stage - 1;
        RgbColor color;
        if (cmd->has_color) {
            color = cmd->color;
            wanted.dpi_color[idx] = color;
            wanted.dpi_colors_valid = true;
        } else if (before->dpi_colors_valid) {
            color = before->dpi_color[idx];
        } else {
            fputs("Could not read existing DPI stage colors. Pass --color <RRGGBB> explicitly.\n",
                  stderr);
            return false;
        }
        if (!harpe_build_set_dpi(rid, cmd->dpi_stage, cmd->dpi_value, color, &write)) {
            fputs("Invalid DPI stage or value.\n", stderr);
            return false;
        }
        wanted.dpi[idx] = cmd->dpi_value;
        break;
    }
    case op_set_rate:
        label = "Polling rate";
        if (harpe_rate_hz(cmd->rate_code) > harpe_base_max_rate) {
            if (connection->mode == conn_mode_wired) {
                fputs("Polling rates above 1000 Hz require an active ROG Polling Rate Booster "
                      "(wired USB mode caps at 1000 Hz on Harpe Ace Aim Lab Edition).\n",
                      stderr);
                return false;
            }
            if (before->booster != booster_active) {
                fputs("The requested polling rate needs an active ROG Polling Rate Booster.\n",
                      stderr);
                return false;
            }
        }
        if (!harpe_build_set_rate(rid, cmd->rate_code, &write)) {
            fputs("Invalid polling rate code.\n", stderr);
            return false;
        }
        wanted.rate_code = cmd->rate_code;
        break;
    case op_set_angle_snapping:
        label = "Angle snapping";
        write = harpe_build_set_angle_snapping(rid, cmd->angle_snapping);
        wanted.angle_snapping = cmd->angle_snapping;
        break;
    case op_set_angle_adjust:
        label = "Angle adjustment";
        if (!harpe_build_set_angle_adjust(rid, cmd->angle_degrees, &write)) {
            fputs("Invalid angle adjustment value (-30..30).\n", stderr);
            return false;
        }
        wanted.angle_degrees = cmd->angle_degrees;
        break;
    case op_set_lod:
        label = "Lift-off distance";
        fputs("Note: setting lift-off distance (51 35) also resets surface calibration to default.\n",
              stderr);
        write = harpe_build_set_lod(rid, cmd->lod);
        wanted.lod = cmd->lod;
        wanted.lod_valid = true;
        break;
    case op_set_debounce:
        label = "Debounce time";
        suggest_wired = true;
        if (!harpe_build_set_debounce(rid, cmd->debounce, &write)) {
            fputs("Invalid debounce value (expected 12|16|20|24|28|32 ms).\n", stderr);
            return false;
        }
        wanted.debounce_raw = (uint8_t)cmd->debounce;
        wanted.debounce_valid = true;
        break;
    case op_set_accel:
        label = "Acceleration";
        suggest_wired = true;
        if (!before->accel_valid) {
            fputs("Acceleration could not be read in the current connection mode.\n", stderr);
            if (connection->mode == conn_mode_omni)
                fputs("Hint: retry with wired USB connection (--mode wired).\n", stderr);
            return false;
        }
        if (!harpe_build_set_accel(rid, cmd->accel_value, &write)) {
            fputs("Invalid acceleration value (0-9).\n", stderr);
            return false;
        }
        wanted.acceleration = cmd->accel_value;
        wanted.accel_valid = true;
        break;
    case op_set_decel:
        label = "Deceleration";
        suggest_wired = true;
        if (!before->accel_valid) {
            fputs("Deceleration could not be read in the current connection mode.\n", stderr);
            if (connection->mode == conn_mode_omni)
                fputs("Hint: retry with wired USB connection (--mode wired).\n", stderr);
            return false;
        }
        if (!harpe_build_set_decel(rid, cmd->accel_value, &write)) {
            fputs("Invalid deceleration value (0-9).\n", stderr);
            return false;
        }
        wanted.deceleration = cmd->accel_value;
        wanted.accel_valid = true;
        break;
    default:
        return false;
    }

    if (settings_field_matches(before, &wanted, cmd->operation, cmd->dpi_stage)) {
        harpe_print_status(stdout, before, connection->mode, false);
        return true;
    }

    if (!send_write(connection, label, write, suggest_wired))
        return false;

    MouseSettings check;
    if (!read_all_settings(connection, wanted.booster, &check) ||
        !settings_field_matches(&check, &wanted, cmd->operation, cmd->dpi_stage)) {
        fputs("The change did not verify. Run 'status' to check the mouse before retrying.\n",
              stderr);
        return false;
    }

    if (!cmd->no_save) {
        if (!flush_onboard(connection))
            return false;
        if (!read_all_settings(connection, wanted.booster, &check) ||
            !settings_field_matches(&check, &wanted, cmd->operation, cmd->dpi_stage)) {
            fputs("Could not verify the saved settings. Run 'status' to check the mouse.\n",
                  stderr);
            return false;
        }
    } else {
        fputs("Applied live (--no-save); onboard flash was not updated.\n", stderr);
    }

    harpe_print_status(stdout, &check, connection->mode, false);
    return true;
}

int main(int argc, char **argv)
{
    if (argc == 2 && (strcmp(argv[1], "--help") == 0 || strcmp(argv[1], "-h") == 0)) {
        harpe_usage(stdout);
        return EXIT_SUCCESS;
    }

    Command command;
    char err_buf[256];
    if (!harpe_parse_command(argc, argv, &command, err_buf, sizeof(err_buf))) {
        if (err_buf[0] != '\0')
            fprintf(stderr, "Error: %s\n\n", err_buf);
        harpe_usage(stderr);
        return EXIT_FAILURE;
    }

    Connection connection = {0};
    if (!connect_device(&connection, command.mode))
        return EXIT_FAILURE;

    bool success = identify_device(&connection);
    if (success) {
        if (command.operation == op_rgb_status) {
            success = run_rgb_status(&connection, command.show_raw);
        } else if (command.operation == op_rgb_set) {
            success = run_rgb_set(&connection, &command);
        } else if (command.operation == op_set_power_sleep ||
                   command.operation == op_set_power_low_battery) {
            success = run_power_change(&connection, &command);
        } else {
            BoosterState booster = get_booster(&connection);
            MouseSettings settings;
            success = read_all_settings(&connection, booster, &settings);
            if (success) {
                if (command.operation == op_show_status)
                    harpe_print_status(stdout, &settings, connection.mode, command.show_raw);
                else
                    success = run_settings_change(&connection, &command, &settings);
            }
        }
    }

    close_device(&connection);
    return success ? EXIT_SUCCESS : EXIT_FAILURE;
}
