#pragma once

#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "keyboard_configurator/types.hpp"

namespace kb::cfg {

// Colours taken from the wallpaper, by way of matugen (or pywal, or any JSON
// of "name": "#rrggbb" pairs).
//
// Two kinds of colour come out of it, both usable as `@name` in any colour
// setting:
//  - the file's own roles: @primary, @tertiary_container, @surface, ...
//  - LED colours derived from them. Material You colours are pastels built
//    for text on a screen; on an RGB LED a pastel reads as off-white. These
//    keep each role's hue but push it to full saturation at a lightness that
//    suits the job:
//      @accent   @accent2   @accent3   primary / secondary / tertiary, vivid
//      @deep     @deep3                dark, saturated primary / tertiary
//      @glow     @glow3                bright, lightly tinted
//      @bg                             near-black with a hint of the primary
//      @ink                            black
class Theme {
public:
    // Material's baseline violet: what @tokens mean when there is no theme
    // file yet, so a themed config always loads.
    [[nodiscard]] static Theme fallback();

    // Empty with `error` set when the file is missing or has no colours.
    [[nodiscard]] static std::optional<Theme> fromFile(const std::string& path, std::string* error);

    // Where matugen and pywal output usually lands, most specific first.
    [[nodiscard]] static std::vector<std::string> candidatePaths();

    // The file it came from; empty for the fallback.
    [[nodiscard]] const std::string& source() const noexcept { return source_; }

    [[nodiscard]] std::optional<RgbColor> color(const std::string& name) const;

    // Replaces each `@name` item of a comma-separated value with its colour.
    // Unknown names are listed in `unknown` and become @accent, so a typo
    // never blanks the keyboard.
    [[nodiscard]] std::string resolve(const std::string& value,
                                      std::vector<std::string>* unknown = nullptr) const;

    // The derived LED colours, in display order, for `sinoctl theme`.
    [[nodiscard]] std::vector<std::pair<std::string, RgbColor>> ledColors() const;

    // The colour settings that make `effect` look its best in a theme, as
    // @tokens. `lead` is "primary" (default) or "tertiary", which swaps the
    // two main hues. Empty for effects whose colours carry meaning (meters,
    // status lights) or that have none.
    [[nodiscard]] static ParameterMap recipe(const std::string& effect, const std::string& lead);

    [[nodiscard]] static bool hasToken(const std::string& value);

    // --- Palette generation ---------------------------------------------
    // A different but related colour set: the wallpaper's primary hue (give
    // or take a little) arranged by a colour-harmony rule, then turned into
    // the same LED roles (@accent, @deep, @glow, ...). Combine with recipe()
    // to get a ready palette for any effect. The same seed always gives the
    // same result.
    //   wallpaper      the wallpaper's own hues, lightly varied
    //   analogous      neighbouring hues: calm
    //   complementary  the primary and its opposite: punchy
    //   split          the primary and the two hues beside its opposite
    //   triad          three evenly spaced hues: playful
    //   mono           one hue, light to dark: minimal
    //   random         any of the above
    [[nodiscard]] static const std::vector<std::string>& harmonies();
    [[nodiscard]] Theme variation(const std::string& harmony, unsigned seed) const;

    // recipe() resolved against this theme: plain "#rrggbb" values.
    [[nodiscard]] ParameterMap palette(const std::string& effect, const std::string& lead = "primary") const;

private:
    void derive();
    void deriveFromHues(double primary, double secondary, double tertiary, double lightness_shift,
                        bool mono);

    std::string source_;
    std::map<std::string, RgbColor> roles_;
    double hue_primary_{300.0};
    double hue_secondary_{325.0};
    double hue_tertiary_{90.0};
    // How saturated the LED colours are, as a share of the most sRGB allows.
    // Follows the wallpaper: a muted wallpaper gives soft colours rather
    // than neon ones.
    double chroma_share_{0.85};
};

}  // namespace kb::cfg
