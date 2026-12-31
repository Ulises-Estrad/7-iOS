#pragma once
// Portable parts of the Windows playtestfix1206 Graphics page.
#include <array>
#include <algorithm>
#include <cstdint>
#include <cmath>
#include <cstdio>
#include <cstring>
namespace rr7 {
enum { RR7_GRAPHICS_UI_WIDTH = 960, RR7_GRAPHICS_UI_HEIGHT = 540 };

typedef struct {
    unsigned resolution, anisotropy, mipmaps, antialiasing, borderless, window_size;
} rr7_graphics_config;
constexpr rr7_graphics_config defaults{100, 0, 0, 0, 1, 100};

constexpr unsigned up = 0x0010, down = 0x0040, left = 0x0080, right = 0x0020;
constexpr unsigned cancel = 0x2000, confirm = 0x4000;

struct Field {
    const wchar_t* name;
    const char* title;
    unsigned rr7_graphics_config::*value;
    std::array<unsigned, 5> numbers;
    std::array<const char*, 5> labels;
    unsigned count;
    const char* help;
};

constexpr unsigned scale_min = 25, scale_max = 200;

const Field fields[] = {
    {L"resolution_scale", "Resolution Scale", &rr7_graphics_config::resolution,
     {}, {}, scale_max-scale_min+1, "Set the 3D resolution relative to the output size."},
    {L"antialiasing", "Anti-aliasing", &rr7_graphics_config::antialiasing,
     {0,1}, {"Off","FXAA"}, 2, "Smooth jagged edges with FXAA."},
    {L"anisotropic_filtering", "Texture Filtering", &rr7_graphics_config::anisotropy,
     {0,2,4,8,16}, {"Original","2x","4x","8x","16x"}, 5, "Sharpen textures viewed at shallow angles."},
    {L"texture_mipmaps", "Texture Mipmaps", &rr7_graphics_config::mipmaps,
     {0,1}, {"Off","On"}, 2, "Reduce texture shimmer in the distance."},
    {L"borderless", "Window Mode", &rr7_graphics_config::borderless,
     {0,1}, {"Windowed","Borderless"}, 2, "Select the window mode for the game."},
    {nullptr, "Output Size", nullptr, {}, {}, 0, "Current game window dimensions in pixels."},
};
constexpr unsigned reset_row = sizeof(fields) / sizeof(*fields);
constexpr unsigned apply_row = reset_row + 1;
unsigned field_index(const Field& field, unsigned value)
{
    if (field.value == &rr7_graphics_config::resolution)
        return value >= scale_min && value <= scale_max ? value-scale_min : field.count;
    for (unsigned i = 0; i < field.count; ++i) {
        if (field.numbers[i] == value) return i;
    }
    return field.count;
}

unsigned step_field(const Field& field, unsigned value, bool decrease)
{
    if (field.value == &rr7_graphics_config::resolution)
        return decrease ? std::max(scale_min,value-1) : std::min(scale_max,value+1);
    const auto index = field_index(field,value);
    const auto step = decrease ? field.count-1 : 1;
    return field.numbers[(index+step)%field.count];
}

enum class OptionSound : uint8_t { confirm=0, move=4, adjust=8 };
struct GraphicsPage {
    rr7_graphics_config selected = defaults;
    const char* status = nullptr;
    unsigned focused = 0, held_direction = 0;
    uint64_t next_repeat = 0;
    bool fixed_window = false;

    const char* help() const {
        if (status) return status;
        const unsigned row=focused;
        if (row < reset_row) return fields[row].help;
        return row == reset_row ? "Select the default graphics settings." : "Apply and save the selected settings.";
    }
    template<class Queue, class Save>
    bool input(unsigned held, unsigned pressed, uint64_t now, Queue queue_sound, Save save_config) {
        const unsigned directions = held & (up|down|left|right);
        if (directions != held_direction) {
            held_direction = directions;
            next_repeat = now + 350;
        } else if (directions && !(directions & (directions-1)) && now >= next_repeat) {
            pressed |= directions;
            next_repeat = now+100;
        }
        const unsigned prior = focused;
        if (pressed & up) focused = focused == 0 ? apply_row : focused-1;
        if (pressed & down) focused = focused == apply_row ? 0 : focused+1;
        if (prior != focused) queue_sound(OptionSound::move);
        if (pressed & (up|down)) status = nullptr;
        if (focused < reset_row && !(fixed_window && fields[focused].value == &rr7_graphics_config::borderless) && fields[focused].value && (pressed & (left|right|confirm))) {
            queue_sound(pressed & confirm ? OptionSound::confirm : OptionSound::adjust);
            const auto& field = fields[focused];
            selected.*field.value = step_field(field,selected.*field.value,(pressed & left) != 0);
            status = nullptr;
        } else if ((pressed & confirm) && focused == reset_row) {
            queue_sound(OptionSound::confirm);
            selected = defaults;
            status = "Defaults selected. Choose Apply to save.";
        } else if ((pressed & confirm) && focused == apply_row) {
            queue_sound(OptionSound::confirm);
            const bool saved = save_config();
            status = saved ? "Graphics settings applied." : "Could not save settings. Try again.";
        }
        return pressed != 0;
    }
};
}
