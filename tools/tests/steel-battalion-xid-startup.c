/* Exercise the actual USB report with controllable host pad and key state. */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "usb_gamepad.h"
#include "xinput_xbox.h"

static XBOX_INPUT_STATE host_state;
static unsigned char keys[256];

DWORD xbox_InputGetState(DWORD port, XBOX_INPUT_STATE *state)
{
    (void)port;
    *state = host_state;
    return ERROR_SUCCESS;
}

int xbox_FramebufferKeyDown(int vk)
{
    return (unsigned)vk < sizeof(keys) && keys[vk];
}

static void check(int ok, const char *text)
{
    if (!ok) {
        fprintf(stderr, "FAIL: %s\n", text);
        exit(1);
    }
    printf("PASS: %s\n", text);
}

static void report(int port, uint8_t out[26])
{
    if (usb_gamepad_report(port, out, 26) != 26 || out[0] || out[1] != 26) {
        fputs("FAIL: invalid Steel Battalion report header\n", stderr);
        exit(1);
    }
}

static unsigned report_word(const uint8_t *data)
{
    return data[0] | (unsigned)data[1] << 8;
}

int main(int argc, char **argv)
{
    uint8_t out[26];
    _putenv_s("RECOMP_KEYBOARD", "1");
    if (argc == 2 && !strcmp(argv[1], "standard")) {
        _putenv_s("RECOMP_USB_PROFILE", "");
        host_state.Gamepad.bAnalogButtons[XBOX_BUTTON_Y] = 0xFF;
        host_state.Gamepad.bAnalogButtons[XBOX_BUTTON_BLACK] = 0x80;
        keys['6'] = 1;
        keys[VK_OEM_PLUS] = 1;
        host_state.Gamepad.wButtons = XBOX_GAMEPAD_RIGHT_THUMB;
        check(usb_gamepad_report(0, out, sizeof(out)) == 20 && out[1] == 20
              && out[2] == 0x80 && out[7] == 0xFF && out[8] == 0x80 && !out[3] && !out[6],
              "generic Xbox report keeps its host button bytes");
        return 0;
    }
    _putenv_s("RECOMP_USB_PROFILE", "steel-battalion");
    report(0, out);
    check(!out[2] && !out[6] && out[25] == 0xFF,
          "startup controls are released with gear in neutral");

    host_state.Gamepad.bAnalogButtons[XBOX_BUTTON_A] = 0xFF;
    host_state.Gamepad.bAnalogButtons[XBOX_BUTTON_Y] = 0xFF;
    report(0, out);
    check(out[2] == 0x11, "Y drives Cockpit Hatch alongside the existing Main Weapon");
    host_state.Gamepad.bAnalogButtons[XBOX_BUTTON_Y] = 0;
    host_state.Gamepad.bAnalogButtons[XBOX_BUTTON_BLACK] = 0xFF;
    host_state.Gamepad.wButtons = XBOX_GAMEPAD_START;
    report(0, out);
    check(out[2] == 0x61, "left shoulder drives Ignition alongside Start and Main Weapon");
    memset(&host_state, 0, sizeof(host_state));
    report(0, out);
    check(!out[2], "startup buttons release on the next report");

    static const int switches[] = {'6', '7', '8', '9', '0'};
    for (unsigned i = 0; i < _countof(switches); ++i) {
        keys[switches[i]] = 1;
        report(0, out);
        check(out[6] == (0x04u << i), "each switch has its own physical report bit");
        report(0, out);
        check(out[6] == (0x04u << i), "a held key does not retoggle its switch");
        keys[switches[i]] = 0;
        report(0, out);
        check(out[6] == (0x04u << i), "physical switch state survives key release");
        report(1, out);
        check(!out[6], "host keyboard switch state belongs only to port 1");
        keys[switches[i]] = 1;
        report(0, out);
        check(!out[6], "a second press flips the same switch off");
        keys[switches[i]] = 0;
        report(0, out);
    }

    host_state.Gamepad.wButtons = XBOX_GAMEPAD_DPAD_UP;
    host_state.Gamepad.bAnalogButtons[XBOX_BUTTON_LTRIGGER] = 127;
    host_state.Gamepad.bAnalogButtons[XBOX_BUTTON_RTRIGGER] = 255;
    report(0, out);
    check(out[25] == 1 && out[20] == 127 && out[21] == 127
          && out[22] == 255 && out[23] == 255,
          "first gear and brake/acceleration appear in original report fields");
    report(0, out);
    check(out[25] == 1, "held shift moves through only one gear");
    host_state.Gamepad.wButtons = XBOX_GAMEPAD_DPAD_DOWN;
    report(0, out);
    check(out[25] == 0xFF, "downshifting returns to neutral");
    host_state.Gamepad.wButtons = 0;
    report(0, out);
    host_state.Gamepad.wButtons = XBOX_GAMEPAD_DPAD_DOWN;
    report(0, out);
    check(out[25] == 0xFE, "next downshift selects the original reverse value");

    keys[VK_OEM_PLUS] = 1;
    report(0, out);
    check(out[3] == 0x08 && out[25] == 0xFE, "zoom in sets its original report bit");
    report(1, out);
    check(!out[3], "keyboard zoom is limited to the first controller");
    keys[VK_OEM_PLUS] = 0;
    keys[VK_SUBTRACT] = 1;
    report(0, out);
    check(out[3] == 0x10, "keypad minus sets only the zoom-out bit");
    keys[VK_SUBTRACT] = 0;
    report(0, out);
    check(!out[3], "zoom buttons clear when released");

    keys['6'] = 1;
    host_state.Gamepad.wButtons = XBOX_GAMEPAD_RIGHT_THUMB;
    report(0, out);
    check(out[6] == 0x06, "sight recenter coexists with the first toggle");
    report(0, out);
    check(out[6] == 0x06, "a held recenter remains pressed");
    keys['6'] = 0;
    host_state.Gamepad.wButtons = 0;
    report(0, out);
    check(out[6] == 0x04, "recenter releases without changing the toggle");

    check((0xFFFFu - report_word(&out[16])) >> 8 == 0,
          "the original decoder reads a neutral vertical camera axis");
    host_state.Gamepad.sThumbLX = -16384;
    host_state.Gamepad.sThumbRX = 32767;
    host_state.Gamepad.sThumbRY = 16384;
    host_state.Gamepad.bAnalogButtons[XBOX_BUTTON_WHITE] = 255;
    report(0, out);
    check(report_word(&out[12]) == 0xC000 && report_word(&out[14]) == 0x7FFF,
          "right bumper gives camera and steering independent horizontal axes");
    check((0xFFFFu - report_word(&out[16])) >> 8 == 64,
          "right-stick up reports a positive guest camera value");
    check(report_word(&out[8]) == 32768 && report_word(&out[10]) == 32768,
          "aim remains centered during camera adjustment");
    host_state.Gamepad.bAnalogButtons[XBOX_BUTTON_WHITE] = 0;
    host_state.Gamepad.sThumbLY = -16384;
    report(0, out);
    check(report_word(&out[8]) == 65535 && report_word(&out[10]) == 16384
          && report_word(&out[14]) == 0xC000
          && (0xFFFFu - report_word(&out[16])) >> 8 == 192,
          "bumper release restores normal aim and left-stick menu navigation");
    return 0;
}
