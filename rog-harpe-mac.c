/*
 * ROG Harpe Ace Aim Lab Edition via the ROG OMNI Receiver on macOS.
 *
 * Build:
 *   clang -std=c17 -O2 -Wall -Wextra -Wpedantic rog-harpe-mac.c \
 *     -framework IOKit -framework CoreFoundation -o rog-harpe-mac
 *
 * Protocol references (independent implementation):
 * https://github.com/seerge/g-helper/blob/main/app/Peripherals/Mouse/AsusMouse.cs
 * https://github.com/dvalfrid/rigstats/blob/main/docs/control-architecture.md
 */

#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOReturn.h>
#include <IOKit/hid/IOHIDLib.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
    asus_vendor = 0x0b05,
    omni_product = 0x1ace,
    harpe_product = 0x1a94,
    vendor_page = 0xff02,
    receiver_report = 1,
    mouse_report = 3,
    report_size = 64,
    stage_count = 4,
    dpi_step = 50,
    max_dpi = 36000,
    base_rate = 1000
};

static const int rates[] = {125, 250, 500, 1000, 2000, 4000, 8000};
enum { rate_count = sizeof(rates) / sizeof(rates[0]) };

typedef struct {
    uint8_t bytes[report_size];
} Report;

typedef enum {
    reply_pending,
    reply_ok,
    reply_failed,
    reply_timed_out
} Reply;

typedef struct {
    IOHIDManagerRef manager;
    IOHIDDeviceRef handle;
    Report input;
    Report response;
    Report request;
    size_t header_length;
    Reply reply;
    bool waiting;
} Connection;

typedef enum { booster_unknown, booster_inactive, booster_active } Booster;

typedef struct {
    int profile;
    int active_stage;
    int dpi[stage_count];
    int rate_code;
    Booster booster;
} Settings;

typedef struct {
    IOHIDDeviceRef device;
    size_t count;
} ReceiverMatch;

typedef enum { show_settings, set_dpi, select_stage, set_rate } Operation;

typedef struct {
    Operation operation;
    int value;
    int dpi_stage;
} Command;

static void usage(FILE *out)
{
    fputs(
        "ROG Harpe Ace Aim Lab Edition via OMNI (0b05:1ace)\n"
        "  rog-harpe-mac [status]          Read profile, DPI and polling rate\n"
        "  rog-harpe-mac dpi STAGE DPI     Set one stage (1-4, 100-36000 DPI in steps of 50)\n"
        "  rog-harpe-mac stage STAGE       Activate one stage (1-4)\n"
        "  rog-harpe-mac rate HZ          Set 125/250/500/1000/2000/4000/8000 Hz\n"
        "  2000 Hz and above require an active ROG Polling Rate Booster.\n",
        out);
}

static int number(const char *arg, int minimum, int maximum)
{
    char *end = NULL;
    errno = 0;
    long value = strtol(arg, &end, 10);
    if (errno != 0 || end == arg || *end != '\0' || value < minimum || value > maximum)
        return -1;
    return (int)value;
}

static int code_for_rate(int hz)
{
    for (int code = 0; code < rate_count; ++code) {
        if (rates[code] == hz)
            return code;
    }
    return -1;
}

static bool parse_command(int argc, char **argv, Command *command)
{
    if (argc == 1 || (argc == 2 && strcmp(argv[1], "status") == 0)) {
        command->operation = show_settings;
        return true;
    }
    if (argc == 4 && strcmp(argv[1], "dpi") == 0) {
        command->operation = set_dpi;
        command->dpi_stage = number(argv[2], 1, stage_count);
        command->value = number(argv[3], 100, max_dpi);
        return command->dpi_stage > 0 && command->value > 0 && command->value % dpi_step == 0;
    }
    if (argc == 3 && strcmp(argv[1], "stage") == 0) {
        command->operation = select_stage;
        command->value = number(argv[2], 1, stage_count);
        return command->value > 0;
    }
    if (argc == 3 && strcmp(argv[1], "rate") == 0) {
        command->operation = set_rate;
        command->value = code_for_rate(number(argv[2], rates[0], rates[rate_count - 1]));
        return command->value >= 0;
    }
    return false;
}

static int device_number(IOHIDDeviceRef device, CFStringRef key)
{
    CFTypeRef property = IOHIDDeviceGetProperty(device, key);
    int value = -1;
    if (property && CFGetTypeID(property) == CFNumberGetTypeID())
        CFNumberGetValue((CFNumberRef)property, kCFNumberIntType, &value);
    return value;
}

static void find_vendor_interface(const void *value, void *context)
{
    IOHIDDeviceRef device = (IOHIDDeviceRef)value;
    ReceiverMatch *match = context;
    if (device_number(device, CFSTR(kIOHIDPrimaryUsagePageKey)) != vendor_page ||
        device_number(device, CFSTR(kIOHIDPrimaryUsageKey)) != 1 ||
        device_number(device, CFSTR(kIOHIDMaxInputReportSizeKey)) != report_size ||
        device_number(device, CFSTR(kIOHIDMaxOutputReportSizeKey)) != report_size)
        return;
    match->device = device;
    ++match->count;
}

static bool find_receiver(Connection *connection)
{
    IOHIDManagerRef manager = IOHIDManagerCreate(kCFAllocatorDefault, kIOHIDOptionsTypeNone);
    if (!manager)
        return false;

    int vid = asus_vendor;
    int pid = omni_product;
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

    ReceiverMatch match = {0};
    if (criteria) {
        IOHIDManagerSetDeviceMatching(manager, criteria);
        CFSetRef devices = IOHIDManagerCopyDevices(manager);
        if (devices) {
            CFSetApplyFunction(devices, find_vendor_interface, &match);
            if (match.count == 1)
                CFRetain(match.device);
            CFRelease(devices);
        }
        CFRelease(criteria);
    }
    if (vendor)
        CFRelease(vendor);
    if (product)
        CFRelease(product);
    if (match.count != 1) {
        fprintf(stderr, "Expected one ROG OMNI configuration interface (0b05:1ace), found %zu.\n",
                match.count);
        CFRelease(manager);
        return false;
    }
    connection->manager = manager;
    connection->handle = match.device;
    return true;
}

static void receive_report(void *context, IOReturn result, void *sender,
                           IOHIDReportType type, uint32_t id, uint8_t *data, CFIndex length)
{
    (void)sender;
    Connection *connection = context;
    if (!connection->waiting || result != kIOReturnSuccess || type != kIOHIDReportTypeInput ||
        id != connection->request.bytes[0] || length != report_size || data[0] != id)
        return;

    if (data[1] == 0xff && data[2] == 0xaa) {
        connection->reply = reply_failed;
    } else if (memcmp(data, connection->request.bytes, connection->header_length) == 0) {
        if (data[5] == 0xff && data[6] == 0xaa) {
            connection->reply = reply_failed;
        } else {
            memcpy(connection->response.bytes, data, report_size);
            connection->reply = reply_ok;
        }
    }
    if (connection->reply != reply_pending) {
        connection->waiting = false;
        CFRunLoopStop(CFRunLoopGetCurrent());
    }
}

static bool connect_receiver(Connection *connection)
{
    if (!find_receiver(connection))
        return false;
    IOReturn error = IOHIDDeviceOpen(connection->handle, kIOHIDOptionsTypeNone);
    if (error != kIOReturnSuccess) {
        fprintf(stderr, "Could not open the OMNI configuration interface (IOKit 0x%08x).\n",
                (unsigned int)error);
        if (error == kIOReturnNotPermitted) {
            fputs("If macOS blocked the terminal, allow it in Privacy & Security > Input Monitoring "
                  "and reopen the terminal.\n", stderr);
        }
        CFRelease(connection->handle);
        CFRelease(connection->manager);
        return false;
    }
    IOHIDDeviceRegisterInputReportCallback(connection->handle, connection->input.bytes,
                                          report_size, receive_report, connection);
    IOHIDDeviceScheduleWithRunLoop(connection->handle, CFRunLoopGetCurrent(), kCFRunLoopDefaultMode);
    return true;
}

static void close_receiver(Connection *connection)
{
    IOHIDDeviceUnscheduleFromRunLoop(connection->handle, CFRunLoopGetCurrent(), kCFRunLoopDefaultMode);
    IOHIDDeviceClose(connection->handle, kIOHIDOptionsTypeNone);
    CFRelease(connection->handle);
    CFRelease(connection->manager);
}

static Reply exchange(Connection *connection, Report request, size_t header_length)
{
    connection->request = request;
    connection->header_length = header_length;
    connection->reply = reply_pending;
    connection->waiting = true;
    IOReturn error = IOHIDDeviceSetReport(connection->handle, kIOHIDReportTypeOutput,
                                         request.bytes[0], request.bytes, report_size);
    if (error == kIOReturnSuccess) {
        CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.75, false);
    } else {
        fprintf(stderr, "Could not send HID report (IOKit 0x%08x).\n", (unsigned int)error);
        connection->reply = reply_failed;
    }
    connection->waiting = false;
    if (connection->reply == reply_pending)
        return reply_timed_out;
    return connection->reply;
}

static bool query(Connection *connection, Report request, size_t header_length, Report *response)
{
    Reply result = exchange(connection, request, header_length);
    if (result == reply_timed_out)
        result = exchange(connection, request, header_length);
    if (result != reply_ok)
        return false;
    *response = connection->response;
    return true;
}

static unsigned int uint16_le(const uint8_t *bytes)
{
    return bytes[0] | ((unsigned int)bytes[1] << 8);
}

static bool identify_harpe(Connection *connection)
{
    Report paired;
    if (!query(connection, (Report){{receiver_report, 0xa0, 0x00}}, 3, &paired)) {
        fputs("The OMNI receiver did not return its paired devices.\n", stderr);
        return false;
    }
    size_t count = paired.bytes[3];
    if (count > (report_size - 5) / 4) {
        fputs("The OMNI receiver returned an invalid pairing list.\n", stderr);
        return false;
    }
    for (size_t index = 0; index < count; ++index) {
        const uint8_t *entry = &paired.bytes[5 + 4 * index];
        if (uint16_le(entry) == harpe_product && entry[2] == mouse_report)
            return true;
    }
    fputs("The receiver did not identify a Harpe Ace Aim Lab Edition on its mouse channel.\n", stderr);
    return false;
}

static Booster get_booster(Connection *connection)
{
    Report report;
    if (!query(connection, (Report){{mouse_report, 0x7d, 0x20, 0x02}}, 3, &report))
        return booster_unknown;
    if (report.bytes[5] == 1)
        return booster_active;
    if (report.bytes[5] == 0)
        return booster_inactive;
    return booster_unknown;
}

static bool get_mouse_settings(Connection *connection, Booster booster, Settings *settings)
{
    Report profile, config, dpi;
    if (!query(connection, (Report){{mouse_report, 0x12, 0x00, 0x00}}, 4, &profile) ||
        !query(connection, (Report){{mouse_report, 0x12, 0x04, 0x00}}, 4, &config) ||
        !query(connection, (Report){{mouse_report, 0x12, 0x04, 0x02}}, 4, &dpi)) {
        fputs("The mouse settings could not be read. Wake the mouse and retry.\n", stderr);
        return false;
    }

    settings->profile = profile.bytes[11] + 1;
    settings->active_stage = profile.bytes[12];
    if (settings->profile > 5 || settings->active_stage < 1 || settings->active_stage > stage_count) {
        fputs("The mouse returned an unrecognized profile or stage number.\n", stderr);
        return false;
    }
    for (int i = 0; i < stage_count; ++i) {
        int value = (int)(uint16_le(&dpi.bytes[5 + 4 * i]) + 1) * dpi_step;
        if (value > max_dpi) {
            fputs("The mouse returned an unrecognized DPI value.\n", stderr);
            return false;
        }
        settings->dpi[i] = value;
    }
    settings->booster = booster;
    int wired_code = config.bytes[13] & 7;
    int boosted_code = config.bytes[13] >> 4;
    if (boosted_code == 0)
        boosted_code = wired_code;
    settings->rate_code = booster == booster_active ? boosted_code : wired_code;
    if (settings->rate_code >= rate_count ||
        (booster == booster_unknown && boosted_code != wired_code))
        settings->rate_code = -1;
    return true;
}

static void print_status(const Settings *settings)
{
    puts("ROG Harpe Ace Aim Lab Edition via ROG OMNI (0b05:1ace)");
    printf("Onboard profile: %d\n", settings->profile);
    for (int i = 0; i < stage_count; ++i) {
        printf("DPI stage %d: %5d%s\n", i + 1, settings->dpi[i],
               settings->active_stage == i + 1 ? "  (active)" : "");
    }
    const char *booster = "unknown";
    if (settings->booster == booster_active)
        booster = "active";
    else if (settings->booster == booster_inactive)
        booster = "inactive";
    printf("Booster: %s\n", booster);
    if (settings->rate_code >= 0)
        printf("Configured polling rate: %d Hz\n", rates[settings->rate_code]);
    else
        puts("Configured polling rate: unknown");
}

static bool same_settings(const Settings *actual, const Settings *wanted)
{
    return actual->profile == wanted->profile && actual->active_stage == wanted->active_stage &&
           actual->rate_code == wanted->rate_code &&
           memcmp(actual->dpi, wanted->dpi, sizeof(wanted->dpi)) == 0;
}

static bool prepare_change(Connection *connection, const Command *command,
                           Settings *wanted, Report *write)
{
    *write = (Report){{mouse_report, 0x51, 0x31, 0x00, 0x00}};
    switch (command->operation) {
    case set_dpi: {
        Report colors;
        if (!query(connection, (Report){{mouse_report, 0x12, 0x04, 0x03}}, 4, &colors)) {
            fputs("Could not read stage colors. Move the mouse and retry.\n", stderr);
            return false;
        }
        int stage = command->dpi_stage - 1;
        int encoded = command->value / dpi_step - 1;
        write->bytes[3] = (uint8_t)stage;
        write->bytes[5] = (uint8_t)(encoded & 0xff);
        write->bytes[6] = (uint8_t)(encoded >> 8);
        memcpy(&write->bytes[7], &colors.bytes[5 + 3 * stage], 3);
        wanted->dpi[stage] = command->value;
        return true;
    }
    case select_stage:
        write->bytes[3] = 0x09;
        write->bytes[5] = (uint8_t)command->value;
        wanted->active_stage = command->value;
        return true;
    case set_rate:
        if (rates[command->value] > base_rate && wanted->booster != booster_active) {
            fputs("The requested polling rate needs an active ROG Polling Rate Booster.\n", stderr);
            return false;
        }
        write->bytes[3] = 0x04;
        write->bytes[5] = (uint8_t)command->value;
        wanted->rate_code = command->value;
        return true;
    case show_settings:
        return false;
    }
    return false;
}

static bool apply_change(Connection *connection, const Command *command, const Settings *before)
{
    Settings wanted = *before;
    Report write;
    if (!prepare_change(connection, command, &wanted, &write))
        return false;
    if (same_settings(before, &wanted)) {
        print_status(before);
        return true;
    }

    Reply changed = exchange(connection, write, 3);
    if (changed == reply_failed) {
        fputs("The change was not acknowledged. Run status to check the mouse.\n", stderr);
        return false;
    }

    Settings check;
    if (!get_mouse_settings(connection, wanted.booster, &check) || !same_settings(&check, &wanted)) {
        fputs("The change did not verify. Run status to check the mouse before retrying.\n", stderr);
        return false;
    }

    Reply saved = exchange(connection, (Report){{mouse_report, 0x50, 0x03}}, 3);
    if (saved == reply_timed_out)
        saved = exchange(connection, (Report){{mouse_report, 0x50, 0x03}}, 3);
    if (saved != reply_ok) {
        fputs("The live settings read back correctly. Reconnect and run status to check persistence.\n",
              stderr);
        return false;
    }
    if (!get_mouse_settings(connection, wanted.booster, &check) || !same_settings(&check, &wanted)) {
        fputs("Could not verify the saved settings. Run status to check the mouse.\n", stderr);
        return false;
    }

    print_status(&check);
    return true;
}

int main(int argc, char **argv)
{
    if (argc == 2 && (strcmp(argv[1], "--help") == 0 || strcmp(argv[1], "-h") == 0)) {
        usage(stdout);
        return EXIT_SUCCESS;
    }
    Command command = {0};
    if (!parse_command(argc, argv, &command)) {
        usage(stderr);
        return EXIT_FAILURE;
    }
    Connection connection = {0};
    if (!connect_receiver(&connection))
        return EXIT_FAILURE;

    bool success = identify_harpe(&connection);
    Settings settings;
    if (success)
        success = get_mouse_settings(&connection, get_booster(&connection), &settings);
    if (success) {
        if (command.operation == show_settings)
            print_status(&settings);
        else
            success = apply_change(&connection, &command, &settings);
    }

    close_receiver(&connection);
    return success ? EXIT_SUCCESS : EXIT_FAILURE;
}
