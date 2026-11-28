#include "keyboard_configurator/effect_engine.hpp"

#include <algorithm>
#include <stdexcept>

namespace kb::cfg {

EffectEngine::EffectEngine(const KeyboardModel& model, DeviceTransport& transport)
    : model_(model), transport_(transport), frame_(model.keyCount()),
      layer_frame_(model.keyCount()) {}

void EffectEngine::setPresets(std::vector<std::unique_ptr<LightingPreset>> presets) {
    presets_ = std::move(presets);
    
    // Clear state dependent on presets
    active_draw_list_.clear(); 
    preset_ids_.clear();
    preset_animated_.clear();
    preset_masks_.clear();
    
    preset_ids_.reserve(presets_.size());
    preset_animated_.reserve(presets_.size());
    
    for (const auto& preset : presets_) {
        preset_ids_.push_back(preset->id());
        preset_animated_.push_back(preset->isAnimated());
    }
    
    frame_.resize(model_.keyCount());
    
    // Default Legacy Behavior: Enable Index 0 only
    preset_enabled_.assign(presets_.size(), false);
    if (!preset_enabled_.empty()) {
        preset_enabled_[0] = true;
    }
    
    // Default masks: all keys affected per preset
    preset_masks_.resize(presets_.size());
    for (auto& mask : preset_masks_) {
        mask.assign(model_.keyCount(), true);
    }

    preset_styles_.assign(presets_.size(), LayerStyle{});
    layer_frame_.resize(model_.keyCount());

    applyKeyActivityProvider();
    applySystemState();
    applyChromaState();
}

void EffectEngine::setPresets(std::vector<std::unique_ptr<LightingPreset>> presets,
                              std::vector<std::vector<bool>> masks) {
    setPresets(std::move(presets));
    if (masks.size() == preset_masks_.size()) {
        const auto kc = model_.keyCount();
        for (std::size_t i = 0; i < masks.size(); ++i) {
            if (masks[i].size() == kc) {
                preset_masks_[i] = std::move(masks[i]);
            }
        }
    }
}

// --- THIS WAS MISSING ---
void EffectEngine::setDrawList(std::vector<std::size_t> draw_list) {
    active_draw_list_ = std::move(draw_list);
}

void EffectEngine::setKeyActivityProvider(KeyActivityProviderPtr provider) {
    key_activity_provider_ = std::move(provider);
    applyKeyActivityProvider();
}

void EffectEngine::setSystemState(SystemStatePtr state) {
    system_state_ = std::move(state);
    applySystemState();
}

void EffectEngine::setChromaState(ChromaStatePtr state) {
    chroma_state_ = std::move(state);
    applyChromaState();
}

void EffectEngine::renderFrame(double time_seconds) {
    if (frame_.size() != model_.keyCount()) {
        frame_.resize(model_.keyCount());
    }

    frame_.fill({0, 0, 0});

    const auto kc = model_.keyCount();
    if (layer_frame_.size() != kc) {
        layer_frame_.resize(kc);
    }

    static const std::vector<bool> kNoMask;

    auto renderLayer = [&](std::size_t idx) {
        if (idx >= presets_.size()) return;

        layer_frame_.fill({0, 0, 0});
        presets_[idx]->render(model_, time_seconds, layer_frame_);

        const auto& mask = (idx < preset_masks_.size()) ? preset_masks_[idx] : kNoMask;
        const LayerStyle style = (idx < preset_styles_.size()) ? preset_styles_[idx] : LayerStyle{};

        // A fully opaque Normal layer is the common case and is just a copy.
        const bool simple = style.blend == BlendMode::Normal && style.opacity >= 1.0;

        for (std::size_t k = 0; k < kc; ++k) {
            if (!mask.empty() && !mask[k]) {
                continue;
            }
            const RgbColor above = layer_frame_.color(k);
            if (simple) {
                frame_.setColor(k, above);
                continue;
            }
            const RgbColor below = frame_.color(k);
            RgbColor blended = blendColors(below, above, style.blend);
            if (style.opacity < 1.0) {
                blended = mixColors(below, blended, style.opacity);
            }
            frame_.setColor(k, blended);
        }
    };

    if (!active_draw_list_.empty()) {
        for (std::size_t idx : active_draw_list_) {
            renderLayer(idx);
        }
    } else {
        for (std::size_t idx = 0; idx < presets_.size(); ++idx) {
            if (!preset_enabled_.empty() && !preset_enabled_[idx]) {
                continue;
            }
            renderLayer(idx);
        }
    }
}

bool EffectEngine::pushFrame() {
    const auto payload = model_.encodeFrame(frame_);
    return transport_.sendFrame(model_, payload);
}

LightingPreset& EffectEngine::presetAt(std::size_t index) {
    if (index >= presets_.size()) {
        throw std::out_of_range("EffectEngine::presetAt index out of range");
    }
    return *presets_[index];
}

const LightingPreset& EffectEngine::presetAt(std::size_t index) const {
    if (index >= presets_.size()) {
        throw std::out_of_range("EffectEngine::presetAt index out of range");
    }
    return *presets_[index];
}

void EffectEngine::setPresetEnabled(std::size_t index, bool enabled) {
    if (index >= presets_.size()) {
        throw std::out_of_range("EffectEngine::setPresetEnabled index out of range");
    }
    if (preset_enabled_.size() != presets_.size()) {
        preset_enabled_.assign(presets_.size(), true);
    }
    preset_enabled_[index] = enabled;
}

bool EffectEngine::presetEnabled(std::size_t index) const {
    if (index >= presets_.size()) {
        throw std::out_of_range("EffectEngine::presetEnabled index out of range");
    }
    if (preset_enabled_.empty()) {
        return true;
    }
    return preset_enabled_[index];
}

bool EffectEngine::hasReactiveEnabled() const {
    if (!active_draw_list_.empty()) {
        for (std::size_t idx : active_draw_list_) {
            if (idx < presets_.size() && presets_[idx]->reactsToKeys()) return true;
        }
        return false;
    }
    for (std::size_t i = 0; i < presets_.size(); ++i) {
        const bool enabled = preset_enabled_.empty() ? true : preset_enabled_[i];
        if (enabled && presets_[i]->reactsToKeys()) return true;
    }
    return false;
}

bool EffectEngine::hasAnimatedEnabled() const {
    if (!active_draw_list_.empty()) {
         for (std::size_t idx : active_draw_list_) {
             if (idx < preset_animated_.size() && preset_animated_[idx]) return true;
             if (idx < presets_.size() && presets_[idx]->isAnimated()) return true;
         }
         return false;
    }

    for (std::size_t i = 0; i < presets_.size(); ++i) {
        const bool enabled = preset_enabled_.empty() ? true : preset_enabled_[i];
        const bool animated = preset_animated_.size() > i ? preset_animated_[i] : presets_[i]->isAnimated();
        if (enabled && animated) {
            return true;
        }
    }
    return false;
}

void EffectEngine::setPresetMask(std::size_t index, const std::vector<bool>& mask) {
    if (index >= preset_masks_.size()) {
        throw std::out_of_range("EffectEngine::setPresetMask index out of range");
    }
    const auto kc = model_.keyCount();
    if (mask.size() != kc) {
        throw std::invalid_argument("EffectEngine::setPresetMask mask size mismatch");
    }
    preset_masks_[index] = mask;
}

void EffectEngine::setPresetMasks(const std::vector<std::vector<bool>>& masks, bool overlay_replace) {
    (void)overlay_replace; 
    const auto pc = presets_.size();
    if (masks.size() != pc) {
        return; 
    }
    const auto kc = model_.keyCount();
    for (std::size_t i = 0; i < pc; ++i) {
        if (masks[i].size() == kc) {
            preset_masks_[i] = masks[i];
        }
    }
}

void EffectEngine::setLayerStyles(std::vector<LayerStyle> styles) {
    styles.resize(presets_.size(), LayerStyle{});
    preset_styles_ = std::move(styles);
}

void EffectEngine::setLayerStyle(std::size_t index, const LayerStyle& style) {
    if (index >= presets_.size()) {
        throw std::out_of_range("EffectEngine::setLayerStyle index out of range");
    }
    preset_styles_.resize(presets_.size(), LayerStyle{});
    preset_styles_[index] = style;
}

LayerStyle EffectEngine::layerStyle(std::size_t index) const {
    if (index < preset_styles_.size()) {
        return preset_styles_[index];
    }
    return LayerStyle{};
}

void EffectEngine::applySystemState() {
    for (auto& preset : presets_) {
        if (preset) {
            preset->setSystemState(system_state_);
        }
    }
}

void EffectEngine::applyChromaState() {
    for (auto& preset : presets_) {
        if (preset) {
            preset->setChromaState(chroma_state_);
        }
    }
}

void EffectEngine::applyKeyActivityProvider() {
    if (presets_.empty()) {
        return;
    }
    for (auto& preset : presets_) {
        if (preset) {
            preset->setKeyActivityProvider(key_activity_provider_);
        }
    }
}

}  // namespace kb::cfg