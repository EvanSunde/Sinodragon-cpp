#include "keyboard_configurator/input_devices.hpp"

#include <fcntl.h>
#include <unistd.h>

#include <libevdev/libevdev.h>

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <system_error>

namespace kb::cfg {

namespace {

constexpr auto kRescanInterval = std::chrono::seconds(2);

}  // namespace

InputDeviceSet::InputDeviceSet(std::string tag, std::string purpose)
    : tag_(std::move(tag)), purpose_(std::move(purpose)) {}

InputDeviceSet::~InputDeviceSet() { closeAll(); }

void InputDeviceSet::closeDevice(Device& device) {
    if (device.dev != nullptr) {
        libevdev_free(device.dev);
        device.dev = nullptr;
    }
    if (device.fd >= 0) {
        ::close(device.fd);
        device.fd = -1;
    }
}

void InputDeviceSet::closeAll() {
    for (auto& device : devices_) {
        closeDevice(device);
    }
    devices_.clear();
    publish();
}

void InputDeviceSet::publish() {
    std::vector<std::string> names;
    for (const auto& device : devices_) {
        const char* name = device.dev != nullptr ? libevdev_get_name(device.dev) : nullptr;
        names.push_back(std::string(name != nullptr ? name : "keyboard") + " (" + device.node + ")");
    }
    std::lock_guard<std::mutex> guard(published_mutex_);
    published_ = std::move(names);
}

std::vector<std::string> InputDeviceSet::describe() const {
    std::lock_guard<std::mutex> guard(published_mutex_);
    return published_;
}

void InputDeviceSet::rescan() {
    namespace fs = std::filesystem;
    next_scan_ = std::chrono::steady_clock::now() + kRescanInterval;

    const fs::path by_path("/dev/input/by-path");
    std::error_code ec;
    if (!fs::exists(by_path, ec)) {
        if (!warned_missing_dir_) {
            std::cerr << tag_ << " /dev/input/by-path is missing; " << purpose_
                      << ". Will keep checking.\n";
            warned_missing_dir_ = true;
        }
        return;
    }
    warned_missing_dir_ = false;

    std::size_t found = 0;
    std::size_t denied = 0;
    for (fs::directory_iterator it(by_path, ec), end; !ec && it != end; it.increment(ec)) {
        const std::string name = it->path().filename().string();
        if (name.find("-kbd") == std::string::npos) {
            continue;
        }
        std::error_code canon_ec;
        const std::string node = fs::canonical(it->path(), canon_ec).string();
        if (canon_ec) {
            continue;  // the link outlived its node; it will be gone shortly
        }
        ++found;
        const bool already_open = std::any_of(devices_.begin(), devices_.end(),
                                              [&](const Device& d) { return d.node == node; });
        if (already_open) {
            continue;
        }

        const int fd = ::open(node.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) {
            if (errno == EACCES || errno == EPERM) {
                ++denied;
            }
            continue;
        }
        libevdev* dev = nullptr;
        if (libevdev_new_from_fd(fd, &dev) != 0) {
            ::close(fd);
            continue;
        }
        devices_.push_back({node, fd, dev});
        std::cout << tag_ << " Reading " << node << " (" << libevdev_get_name(dev) << ").\n";
    }

    publish();

    // A silent failure here looks like "it just doesn't work", so say plainly
    // when keyboards are visible but unreadable -- once, not every scan.
    if (devices_.empty() && found > 0 && denied > 0) {
        if (!warned_denied_) {
            std::cerr << tag_ << " Found " << found
                      << " keyboard(s) but permission was denied on all of them; " << purpose_
                      << ".\n"
                      << std::string(tag_.size(), ' ')
                      << " Install packaging/70-sinodragon.rules (see the README). Will keep "
                         "checking.\n";
            warned_denied_ = true;
        }
    } else if (!devices_.empty()) {
        warned_denied_ = false;
    }
}

void InputDeviceSet::poll(const std::function<void(const input_event&)>& on_event) {
    if (std::chrono::steady_clock::now() >= next_scan_) {
        rescan();
    }

    for (auto it = devices_.begin(); it != devices_.end();) {
        Device& device = *it;
        bool lost = false;
        for (;;) {
            input_event ev{};
            int rc = libevdev_next_event(device.dev, LIBEVDEV_READ_FLAG_NORMAL, &ev);
            if (rc == LIBEVDEV_READ_STATUS_SUCCESS) {
                on_event(ev);
                continue;
            }
            if (rc == LIBEVDEV_READ_STATUS_SYNC) {
                // The kernel buffer overflowed. Drain the resync so libevdev's
                // key state matches the hardware again (a release lost in the
                // overflow would otherwise leave a modifier "held" forever).
                do {
                    rc = libevdev_next_event(device.dev, LIBEVDEV_READ_FLAG_SYNC, &ev);
                } while (rc == LIBEVDEV_READ_STATUS_SYNC);
                if (rc == -EAGAIN || rc == LIBEVDEV_READ_STATUS_SUCCESS) {
                    continue;
                }
            }
            if (rc == -EAGAIN || rc == -EINTR) {
                break;
            }
            // ENODEV on unplug, or anything else unrecoverable on this fd.
            lost = true;
            std::cout << tag_ << " Lost " << device.node << " (" << std::strerror(-rc)
                      << "); will pick it up again when it comes back.\n";
            break;
        }
        if (lost) {
            closeDevice(device);
            it = devices_.erase(it);
            publish();
            // Look again soon: a USB reset brings the node straight back.
            next_scan_ = std::min(next_scan_, std::chrono::steady_clock::now() +
                                                  std::chrono::milliseconds(500));
        } else {
            ++it;
        }
    }
}

bool InputDeviceSet::anyLedOn(unsigned int code) const {
    return std::any_of(devices_.begin(), devices_.end(), [code](const Device& d) {
        return libevdev_has_event_code(d.dev, EV_LED, code) &&
               libevdev_get_event_value(d.dev, EV_LED, code) != 0;
    });
}

bool InputDeviceSet::anyKeyDown(unsigned int code) const {
    return std::any_of(devices_.begin(), devices_.end(), [code](const Device& d) {
        return libevdev_get_event_value(d.dev, EV_KEY, code) != 0;
    });
}

}  // namespace kb::cfg
