"""Compare the portable game code against the measured Windows sources.

Use the original analysis directory, not a copy of the packaged executable.
Only read source files. A missing reference fails the check.
"""
import argparse
from pathlib import Path

shared = Path(__file__).resolve().parents[1] / "shared"


def read(path):
    return path.read_text(encoding="utf-8-sig").replace("\r", "").strip()


def extract(text, start, end):
    begin = text.index(start)
    return text[begin:text.index(end, begin + len(start))].strip()


def compare(analysis):
    layout = analysis / "display_layout983"
    scale = analysis / "display_scale974" / "scale"
    windows = read(layout / "playtestfix1206_3035f942848f__course1074_ship_menu1069_ship_rr7_graphics_menu.cpp")
    graphics = read(shared / "Graphics.hpp")
    windows_ui = read(layout / "local_profile1115_layout.inc")
    ui = read(shared / "GraphicsLayout.hpp")
    desktop = read(layout / "playtest_results1206.inc")
    offline = read(shared / "OfflineMenus.inc")
    tests = [
        ("settings defaults", windows, graphics, "constexpr rr7_graphics_config defaults", ";"),
        ("fields and scale range", windows, graphics, "struct Field", "constexpr unsigned apply_row"),
        ("field stepping", windows, graphics, "unsigned field_index(", "\n}"),
        ("value wrap and bounds", windows, graphics, "unsigned step_field(", "\n}"),
        ("repeat timing", windows, graphics, "if (directions != held_direction)", "const unsigned prior = focused"),
        ("glyph layout", windows_ui, ui, "struct UiGlyph", "struct UiSurface"),
        ("glyph renderer", windows_ui, ui, "struct UiSurface", "\n};"),
        ("frame", windows_ui, ui, "void draw_options_frame", "void draw_options_rule"),
        ("row positions", windows_ui, ui, "int graphics_baseline", "\n"),
        ("offline modes", desktop, offline, "constexpr unsigned offline_main_modes", ";"),
    ]
    for function in ["keep_first_mode", "skip_single_choice_menu", "load_courses_from_main",
                     "initialize_course_preview", "restore_main_menu_from_course",
                     "open_controller_presets", "compact_side_bar", "update_main_help_icons",
                     "compact_main_titles", "change_main_operand", "rr7_single_player_string",
                     "rr7_skip_hidden_row"]:
        tests.append((function, desktop, offline, function+"(", "\n}"))
    mismatches = []
    for name, original, current, start, end in tests:
        a = extract(original, start, end)
        b = extract(current, start, end)
        if [s.strip() for s in a.splitlines()] != [s.strip() for s in b.splitlines()]:
            mismatches.append(name)
    font = "rr7_graphics_font.inc"
    if read(scale / font) != read(shared / font):
        mismatches.append("font")
    if mismatches:
        raise SystemExit("Windows source differences in " + ", ".join(mismatches))
    print(f"PASS: {len(tests)+1} shared code and font comparisons with the Windows snapshot")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("analysis", type=Path)
    compare(parser.parse_args().analysis)
