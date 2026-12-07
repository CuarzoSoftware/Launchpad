#include <Core/Launchpad.h>
#include <CZ/Marco/MApp.h>
#include <systemd/sd-bus.h>
#include <cstring>

// Toggles the Launchpad already running. False if there's none.
static bool ToggleRunning() noexcept
{
    sd_bus *bus {};

    if (sd_bus_open_user(&bus) < 0)
        return false;

    sd_bus_message *call {};
    sd_bus_error error SD_BUS_ERROR_NULL;
    bool done { false };

    if (sd_bus_message_new_method_call(bus, &call, Launchpad::BusName, Launchpad::BusPath, Launchpad::BusName, "Toggle") >= 0 &&
        sd_bus_message_set_auto_start(call, false) >= 0 &&
        sd_bus_message_append(call, "s", "") >= 0)
        done = sd_bus_call(bus, call, 2000000, &error, nullptr) >= 0;

    sd_bus_error_free(&error);
    sd_bus_message_unref(call);
    sd_bus_flush_close_unref(bus);
    return done;
}

int main(int argc, char *argv[])
{
    // --background: starts hidden (e.g. with the session, so it shows right away later)
    const bool background { argc > 1 && strcmp(argv[1], "--background") == 0 };

    if (!background && ToggleRunning())
        return 0;

    Launchpad launchpad;

    if (!launchpad.marco)
        return 1;

    if (!background)
        launchpad.show();

    return launchpad.marco->run();
}
