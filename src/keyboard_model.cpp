#include "keyboard_configurator/keyboard_model.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

#include <linux/input-event-codes.h>

#include "keyboard_configurator/key_color_frame.hpp"

namespace kb::cfg {

namespace {
KeyboardModel::Layout flattenLayout(const KeyboardModel::Layout& layout,
                                    std::vector<std::string>& key_labels,
                                    std::unordered_map<std::string, std::size_t>& key_to_index) {
    KeyboardModel::Layout flattened;
    std::size_t index = 0;
    for (const auto& row : layout) {
        KeyboardModel::LayoutRow flat_row;
        for (const auto& key : row) {
            flat_row.push_back(key);
            if (key != "NAN") {
                key_to_index.emplace(key, index);
            }
            key_labels.push_back(key);
            ++index;
        }
        flattened.push_back(std::move(flat_row));
    }
    return flattened;
}
}  // namespace

KeyboardModel::KeyboardModel(std::string name,
                             std::uint16_t vendor_id,
                             std::uint16_t product_id,
                             std::vector<std::uint8_t> packet_header,
                             std::size_t packet_length,
                             Layout layout,
                             std::optional<std::uint16_t> interface_usage_page,
                             std::optional<std::uint16_t> interface_usage)
    : name_(std::move(name)),
      vendor_id_(vendor_id),
      product_id_(product_id),
      packet_header_(std::move(packet_header)),
      packet_length_(packet_length),
      interface_usage_page_(interface_usage_page),
      interface_usage_(interface_usage) {
    layout_ = flattenLayout(layout, key_labels_, key_to_index_);

    std::size_t widest = 0;
    for (const auto& row : layout_) {
        widest = std::max(widest, row.size());
    }
    column_major_ = layout_.size() > widest;
    grid_width_ = column_major_ ? layout_.size() : widest;
    grid_height_ = column_major_ ? widest : layout_.size();
    grid_cells_.reserve(key_labels_.size());
    for (std::size_t r = 0; r < layout_.size(); ++r) {
        for (std::size_t c = 0; c < layout_[r].size(); ++c) {
            grid_cells_.push_back(column_major_ ? GridCell{r, c} : GridCell{c, r});
        }
    }
}

KeyboardModel::GridCell KeyboardModel::gridCell(std::size_t key_index) const {
    return key_index < grid_cells_.size() ? grid_cells_[key_index] : GridCell{};
}

std::optional<std::size_t> KeyboardModel::indexForKey(const std::string& label) const {
    auto it = key_to_index_.find(label);
    if (it == key_to_index_.end()) {
        return std::nullopt;
    }
    return it->second;
}

std::optional<std::size_t> KeyboardModel::indexForKeycode(int keycode) const {
    if (keycode < 0 || keycode >= static_cast<int>(keycode_to_index_.size())) {
        return std::nullopt;
    }
    const auto idx = keycode_to_index_[static_cast<std::size_t>(keycode)];
    if (idx == std::numeric_limits<std::size_t>::max()) {
        return std::nullopt;
    }
    return idx;
}

void KeyboardModel::setKeycodeMap(const std::vector<int>& keycodes) {
    if (keycode_to_index_.empty()) {
        keycode_to_index_.assign(KEY_CNT, std::numeric_limits<std::size_t>::max());
    } else {
        std::fill(keycode_to_index_.begin(), keycode_to_index_.end(), std::numeric_limits<std::size_t>::max());
    }

    const auto limit = std::min(keycodes.size(), key_labels_.size());
    for (std::size_t i = 0; i < limit; ++i) {
        const int code = keycodes[i];
        if (code < 0 || code >= KEY_CNT) {
            continue;
        }
        keycode_to_index_[static_cast<std::size_t>(code)] = i;
    }
}

std::vector<std::uint8_t> KeyboardModel::encodeFrame(const KeyColorFrame& frame,
                                                     double brightness) const {
    if (frame.size() != key_labels_.size()) {
        throw std::runtime_error("Frame size does not match keyboard layout");
    }

    const double scale = std::clamp(brightness, 0.0, 1.0);
    const bool dim = scale < 1.0;
    const auto apply = [scale](std::uint8_t channel) {
        return static_cast<std::uint8_t>(std::lround(channel * scale));
    };

    std::vector<std::uint8_t> payload;
    payload.reserve(packet_header_.size() + key_labels_.size() * 3);
    payload.insert(payload.end(), packet_header_.begin(), packet_header_.end());

    for (std::size_t idx = 0; idx < key_labels_.size(); ++idx) {
        const auto& label = key_labels_[idx];
        auto color = frame.color(idx);
        if (label == "NAN") {
            color = {0, 0, 0};
        } else if (dim) {
            color = {apply(color.r), apply(color.g), apply(color.b)};
        }
        payload.push_back(color.r);
        payload.push_back(color.g);
        payload.push_back(color.b);
    }

    if (payload.size() < packet_length_) {
        payload.resize(packet_length_, 0);
    } else if (payload.size() > packet_length_) {
        throw std::runtime_error("Payload exceeds packet length");
    }

    return payload;
}

}  // namespace kb::cfg
