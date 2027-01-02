// Shared Windows playtest_results1206 offline navigation and Options scripts.
// English RR7 SWG integer operands. The original scripts keep ownership of
// menu transitions, animation, profile state and the game-mode identifiers.
namespace {
struct MenuAsset {
    const char* name;
    uint32_t bytecode_begin;
    uint32_t bytecode_end;
};

constexpr MenuAsset menu_assets[] = {
    {"MainMenu", 0x64c, 0x24e5c},
    {"ArcadeTop", 0x184, 0x12ea8},
    {"GTATop", 0x184, 0x17588},
    {"MachineConnectorSticker", 0x3ac, 0x30938},
    {"SaveTop", 0x184, 0x16838},
    {"CommonRaceSelect", 0x454, 0x44a00},
    {"CommonSideBar", 0x49c, 0x53fc},
    {"OptionController", 0x1f0, 0x33318},
    {"OptionRating", 0x190, 0x17f78},
    {"OptionSequence", 0xe4, 0xf14c},
    {"CommonResult", 0x1d8, 0xa2164},
    {"CommonResultPopUp", 0x580, 0xef1c8},
    {"OptionPopUpRSID", 0x7a8, 0x12628},
    {"CommonMessage", 0x33c, 0x19580},
    {"Option", 0x184, 0x1bd28},
    {"OptionPopupStatus", 0x178, 0xfc00},
    {"OptionAVPlayer", 0x43c, 0x27fd8},
    {"CommonCourseSelect", 0x73c, 0x42a40},
    {"Main", 0xe4, 0xefe0},
    {"CommonProfile",0x4c0,0x1c53c},
    {"OptionPopUpMap",0x1d8,0x18510},
    {"OptionPopUpFlag",0x448,0x18090},
};

struct LoadedMenu {
    uint32_t resource;
    unsigned selection;
};
thread_local LoadedMenu loaded_menus[std::size(menu_assets)]{};

void keep_first_mode(uint32_t resource, uint32_t limit, uint32_t cursor_symbol, uint32_t limit_symbol)
{
    // Leave the movie's layout intact. Make the Down handler compare
    // nCursor with itself, so it cannot advance to the second mode.
    if (vm_read32(resource+limit) == limit_symbol)
        vm_write32(resource+limit, cursor_symbol);
}

constexpr unsigned race_menu = 5;
constexpr unsigned sidebar_menu = 6;
constexpr unsigned controller_menu = 7;
constexpr unsigned graphics_menu = 8;
constexpr unsigned options_sequence = 9;
constexpr unsigned result_menu = 10;
constexpr unsigned result_popup = 11;
thread_local unsigned ghost_cursor = 0;

void replace_word(uint32_t resource, uint32_t offset, uint32_t expected, uint32_t replacement)
{
    if (vm_read32(resource+offset) == expected) vm_write32(resource+offset, replacement);
}

void set_y(uint32_t resource, unsigned matrix, float value)
{
    uint32_t bits;
    std::memcpy(&bits, &value, sizeof(bits));
    const uint64_t addr=uint64_t(resource)+vm_read32(resource+0x54)+matrix*64+52;
    if (addr+4<=ppu_vm_size) vm_write32(addr,bits);
}

void skip_single_choice_menu(uint32_t r, bool time_attack)
{
    if (!time_attack) {
        // Let the root finish SetThisGameMode and SetBGM before the child
        // starts the single race. Early entry leaves the old title and sidebar.
        if (vm_read32(r+0x84cc)!=0x3a) return;
        constexpr uint32_t accept[] = {
            0x2e,16,7,0,0,0x8e,0x19,       // McMenu
            0x2e,8,0,0x118,0x49,            // .SelectMenu
            0x2e,8,0,0xb5,0x4d,0x17,0       // .PressAccept()
        };
        for (unsigned i=0;i<std::size(accept);++i) vm_write32(r+0x84b8+4*i,accept[i]);
        replace_word(r,0x1adc,0x2e,0x2f);
        replace_word(r,0x1ae0,0x10,0x1afc-0x1ae4);
        return;
    }
    constexpr uint32_t entry=0x3420;
    if (vm_read32(r+entry+12)!=0x9c) return;
    uint32_t at = entry;
    auto emit = [&](std::initializer_list<uint32_t> words) {
        for (uint32_t value : words) { vm_write32(r+at,value); at+=4; }
    };
    emit({0x2e,16,0,0x197,7,1,0x1a}); // nCursor = 1.
    {
        emit({0x2e,16,0,0x1aa,7,1,0x1a});       // nSubCursor = Course and Machine.
        emit({0x2e,16,0,0x9b,0,0x13e,0x1a});    // MenuLevel = Sub.
        emit({0x2e,32,7,0,7,500,7,2,0,0x11b,0x19,0x2e,8,0,0x126,0x4d,0x17});
    }
    // Invoke the actual single-race setup and the stock course transition.
    emit({0x2e,16,7,0,0,0xbe,0x38,0x17,0});
}

// Main and MainMenu contain the same English mode dispatcher with different
// symbol indices. Both can run on first entry or when returning from a race.
void load_courses_from_main(uint32_t resource, bool main_menu)
{
    const uint32_t shift = main_menu ? 0 : 0x5a18;
    const uint32_t base = resource - shift;
    if (vm_read32(base+0xb85c)!=30 || vm_read32(base+0xbcd4)!=0x5c ||
        vm_read32(base+0xbd20)!=0 || vm_read32(base+0xbdd0)!=0x58) return;
    // Save the authored calls before reusing their space. Keep the separate
    // restore-machine path and the main movie's real title/message animations.
    uint32_t load[15],set_mode[15],arcade_title[20];
    auto copy_words=[&](auto& dst,uint32_t offset) {
        for (auto& word : dst) { word=vm_read32(base+offset); offset+=4; }
    };
    copy_words(load,0xb88c);
    copy_words(set_mode,0xbbfc);
    copy_words(arcade_title,0xbd34);
    load[5]=main_menu ? 0x13 : 0x10; // CommonCourseSelectID
    set_mode[3]=41;                 // eArcade_Single
    vm_write32(base+0xb85c,31);      // eGTA_Single
    uint32_t at=0xb88c;
    auto write=[&](uint32_t word) { vm_write32(base+at,word); at+=4; };
    auto jump=[&](uint32_t target) { write(0x2f);write(target-(at+4)); };
    auto single=[&](uint32_t key) {
        // SWG.SetIntData(key, 0), as in the two original single-mode handlers.
        const uint32_t args[]={0x2e,32,7,0,7,key,7,2,0,main_menu?0x1b8u:0x1aau,0x19,
                               0x2e,8,0,main_menu?0x1c4u:0x1b6u,0x4d,0x17};
        for (auto word : args) write(word);
    };
    single(500);
    for (auto word : load) write(word);
    jump(0xbb50);  // Original Time Attack background, heading and help.
    const uint32_t arcade_chrome=at;
    for (auto word : arcade_title) write(word);
    jump(0xbba0);  // StartTitleAndMsg and StartMsgSide, shared with Time Attack.
    vm_write32(base+0xbcd4,arcade_chrome-0xbcd8); // Return from MachineSelect.
    at=0xbcd8;
    for (auto word : set_mode) write(word);
    single(600);
    for (auto word : load) write(word);
    jump(arcade_chrome);
}

// Each of the three preview layers starts on S1, before the saved selection
// reaches the course animation. Park new clips on a stop-only frame. When S1
// is actually selected, use its existing hold frame with the same photograph.
void initialize_course_preview(uint32_t resource)
{
    constexpr uint32_t stop_command=0x2d970;
    constexpr uint32_t frames[]={0x19a4c,0x19e6c,0x1a28c};
    constexpr uint32_t labels[]={0x18390,0x18440,0x184f0};
    if (vm_read32(resource+stop_command)!=0xbba6) return;
    for (unsigned i=0;i<std::size(frames);++i) {
        if (vm_read32(resource+frames[i]+4)!=1 ||
            vm_read32(resource+frames[i]+12)!=2 ||
            vm_read32(resource+labels[i])!=0x55 ||
            vm_read32(resource+labels[i]+4)!=0) return;
    }
    for (unsigned i=0;i<std::size(frames);++i) {
        vm_write32(resource+frames[i],stop_command);
        vm_write32(resource+labels[i]+4,1);
    }
}

void restore_main_menu_from_course(uint32_t resource)
{
    // The two callers are Time Attack and Arcade Back. The stock main-menu
    // return loads the existing movie, sends ReLoad, and restores its chrome.
    if (vm_read32(resource+0x1281c)!=0x225 ||
        vm_read32(resource+0xaa54)!=0x87) return;
    constexpr uint32_t restore[] = {
        0x2e,0x10,0x5,0x0,0x0,0xda,0x19,0x2e,0x10,
        0x7,0x2,0x0,0xa5,0x38,0x17,0x2e,0x18,0x0,
        0x14c,0x0,0x1ee,0x0,0x225,0x19,0x2e,0x8,0x0,
        0xda,0x19,0x49,0x2e,0x8,0x0,0x5f,0x19,0x49,
        0x2e,0x10,0x7,0x3,0x0,0x185,0x19,0x2e,0x8,
        0x0,0xa1,0x4d,0x17,0x2e,0x10,0x7,0x0,0x0,
        0x77,0x38,0x17,0x2e,0x18,0x7,0x1,0x7,0x1,
        0x0,0x1c,0x38,0x17,0x2e,0x10,0x7,0x0,0x0,
        0x1c6,0x38,0x17,
    };
    static_assert(sizeof(restore)+8<=0x1295c-0x12810);
    for (unsigned i=0;i<std::size(restore);++i)
        vm_write32(resource+0x12810+4*i,restore[i]);
    // Enter the course's own ending-frame action to release its movie.
    // The other game modes share PressCancel's tail and keep their behavior.
    const uint32_t next=0x12810+sizeof(restore);
    vm_write32(resource+next,0x2f);
    vm_write32(resource+next+4,0x16880-(next+8));
}

void open_controller_presets(uint32_t resource)
{
    // These are the controller-port and steering submenus. Their native movie
    // instances still exist for the timeline, but draw no rows behind the chooser.
    if (vm_read32(resource+0x8984) != 0x2e ||
        vm_read32(resource+0x31108) != 0x9ee) return;
    for (auto sprite : {0x3300cu,0x3319cu}) {
        const auto frames = vm_read32(resource+sprite+12);
        for (unsigned i=0; i<vm_read32(resource+sprite+16); ++i)
            vm_write32(resource+frames+8*i+4,0);
    }
    // Keep both option arrays and the controller diagram's stock initialization.
    // Continue directly into the five-preset timeline for player one.
    constexpr uint32_t enter[] = {
        0x2e,16,0,0x1d5,7,1,0x1a,                 // nSubCursor = 1
        0x2e,16,7,1,7,1,0x2e,8,0,0x195,0x19,    // _root.SetMsgText2(1)
        0x2e,8,0,0x15b,0x4d,0x17,
        0x2e,24,0,0x171,7,1,0,0x1f0,0x19,
        0x2e,8,0,0x19e,0x4d,0x17,0             // this.gotoAndPlay("Sub2")
    };
    for (unsigned i=0;i<std::size(enter);++i) vm_write32(resource+0x8984+4*i,enter[i]);
    replace_word(resource,0x31108,0x9ee,0x9eb); // Use the first-level position.
    replace_word(resource,0x5b8,0xea,0xe8);   // Commit through PressAccept.
    replace_word(resource,0x594,0xed,0xeb);   // Back through PressCancel.
    replace_word(resource,0x6194,0x1b9,0x1b4); // Take the stock commit branch.
}

void compact_side_bar(uint32_t resource)
{
    if (vm_read32(resource+0x54) != 0x59d0 || vm_read32(resource+0x58) != 0x8b) return;
    // The rank bands are independent of the player's badge and distance map.
    for (unsigned i : {0xb,0xc,0xd,0x18,0x19,0x1a,0x1b,0x1c,0x20,0x21,0x22,0x23})
        set_y(resource, i, -2000);
    set_y(resource, 0x25, 174); // World map.
    set_y(resource, 0x26, 229); // Default map marker.
    set_y(resource, 0x1e, 145); // Total distance label.
    set_y(resource, 0x1f, 163.45f); // Local distance value and units.
    // The card is made of two rounded caps and a vertically stretched center.
    set_y(resource, 7, 22);
    set_y(resource, 8, -100);
    replace_word(resource, 0x59d0+8*64+20, 0x42520000u, 0x41f40000u);
    replace_word(resource, 0x14a4, 434, 229);
}

void check_av_replay_before_play(uint32_t resource)
{
    // Two stock timeline frames initialize the same course-ID array. Share
    // the second initializer and use the spare instructions for Play.
    if (std::memcmp(vm_base+resource+0x2a24,vm_base+resource+0x2a88,0x64) ||
        vm_read32(resource+0x7c3c)!=0x2e) return;
    vm_write32(resource+0x2a24,0x2f);
    vm_write32(resource+0x2a28,0x2a88-0x2a2c);
    constexpr uint32_t args[] = {
        0x2e,8,0,0x1ae,0x19,   // aSubCursor
        0x2e,8,7,2,0x49,       // the selected course row
        0x2e,8,7,6,0x44,       // Replay Data opens the picker before a transition
        0x32,0x7eb4-0x2a70,    // leave the menu open for the selection or empty notice
        0x2e,8,7,1,            // stock Play argument
        0x2f,0x7c44-0x2a88
    };
    static_assert(sizeof(args)==0x5c);
    for (unsigned i=0;i<std::size(args);++i) vm_write32(resource+0x2a2c+4*i,args[i]);
    // The integer hook skips zero. Mark this stock Decide operand and restore
    // its original sound argument before the guest consumes it.
    replace_word(resource,0x7ec0,0,9);
    vm_write32(resource+0x7c3c,0x2f);
    vm_write32(resource+0x7c40,0x2a2cu-0x7c44u);
    vm_write32(resource+0x7c44,0x2e);
    vm_write32(resource+0x7c48,16); // original register and member operands follow
}

void remap_time_attack_result_actions(uint32_t resource, std::initializer_list<uint32_t> copies)
{
    // Each timeline copy checks the cursor for finished, unfinished and nitro runs.
    for (uint32_t first_ranking : copies) {
        for (uint32_t variant : {0u, 0x74u, 0xe8u}) {
            const auto ranking = first_ranking + variant;
            replace_word(resource, ranking, 5, 0xffffffffu);
            replace_word(resource, ranking + 0x9cc, 6, 5);
        }
    }
}

// The result movies repeat their Accept handler on several timeline frames.
// Keep the stock return-mode setup, then take the same action as confirming
// Save Replay Data. The sub-menu's Delete command is never entered.
void save_recordings_from_results(uint32_t resource, std::initializer_list<uint32_t> entries)
{
    for (uint32_t replay : entries) {
        for (unsigned kind : {0u,1u}) {
            const uint32_t entry = replay + (kind ? 0x2c4 : 0);
            const uint32_t reset = entry + 0xc0;
            const uint32_t save = entry + (kind ? 0x25b8 : 0x2668);
            if (vm_read32(resource+entry)!=0x2e || vm_read32(resource+reset+12)!=0xffffffffu ||
                vm_read32(resource+save+4)!=8 || vm_read32(resource+reset+0x50)!=0x2e) continue;
            auto jump=[&](uint32_t from,uint32_t to) {
                vm_write32(resource+from,0x2f);
                vm_write32(resource+from+4,to-from-8);
            };
            jump(entry,reset);
            jump(reset+0x50,save);
            // Keep the current results movie onscreen while the guest writes the recording.
            if (vm_read32(resource+save+0x5c)==0x2e && vm_read32(resource+save+0x8c)==0x2e)
                jump(save+0x5c,save+0x8c);
        }
    }
}

void compact_time_attack_results(uint32_t resource)
{
    if (vm_read32(resource+0x54) != 0xa2c00 || vm_read32(resource+0x58) != 0x80a) return;
    // The stock OR chain is DUP, IF(next test's DUP), POP. A successful
    // equality leaves one true on the stack. Consume it at NOT / IF in
    // the preceding five-row case. Landing one word later would branch
    // back into the same comparison forever. Preserve every miss so both
    // Grand Prix cases still reach the six-row menu, including Menu.
    constexpr uint32_t five = 0x71ad8;
    if (vm_read32(resource+five)==0x13 && vm_read32(resource+five+4)==0x32 &&
        vm_read32(resource+five+8)==0x24) {
        for (uint32_t branch : {0x71b30u, 0x71b68u, 0x71ba0u}) {
            if (vm_read32(resource+branch)==0x47 && vm_read32(resource+branch+4)==0x32 &&
                vm_read32(resource+branch+12)==0x17)
                replace_word(resource, branch+8, 0x2c, five-(branch+12));
        }
    }
    remap_time_attack_result_actions(resource, {0x546c, 0x1ae50, 0x30054, 0x4a8f8, 0x5fc2c, 0x776dc});

    // The menu has distinct frames for finished, unfinished and nitro runs.
    // Reuse the stock five-row border and move Menu into the fifth slot.
    struct Frame { uint32_t border, row_five, row_six, cursor_six; };
    constexpr Frame frames[] = {
        {0x9f0cc, 0x9f128, 0x9f13c, 0x9f19c},
        {0x9f23c, 0x9f28c, 0x9f2a0, 0x9f300},
        {0x9f3a0, 0x9f3f4, 0x9f408, 0x9f468},
    };
    for (const Frame& frame : frames) {
        replace_word(resource, frame.border, 0x118, 0x125);
        replace_word(resource, frame.row_five, 0x11c, 0x110);
        replace_word(resource, frame.row_six, 0x7b2, 0x48);
        replace_word(resource, frame.cursor_six, 0x7b4, 0x48);
    }
    // Hide the leaderboard's title, timestamp, entries and separator.
    for (unsigned i : {0x48,0x53,0x54,0x55,0x56,0x57,0x58,0x59,0x60,0x61,0x6c,0x6d})
        set_y(resource, i, -2000);
    set_y(resource, 0x49, -40); // The local player's name below the race total.
}


constexpr unsigned offline_main_modes[] = {1, 3, 4, 6, 9};
constexpr uint32_t main_title_read[] = {
    0x189c, 0x1a04, 0x1b78, 0x1ce0, 0x1e54,
    0x1fa8, 0x211c, 0x2284, 0x23f8, 0x2560,
};

void update_main_help_icons(uint32_t resource)
{
    // Every icon slot has one authored frame per main-menu mode and a blank
    // tenth frame. Use the stock icon placements in a shorter row.
    constexpr uint32_t slots[] = {0x1dd3c, 0x1dc34, 0x1db30, 0x1da2c, 0x1d934,
                                  0x1d84c, 0x1d764, 0x1d69c, 0x1d5f4};
    if (vm_read32(resource+slots[0]+16) != 0x1dcac ||
        vm_read32(resource+slots[0]+24) != 0x1dcc0 ||
        vm_read32(resource+slots[0]+56) != 0x1dd10 ||
        vm_read32(resource+slots[8]) != 0x1d5ac) return;
    auto set_frame = [&](unsigned mode, const auto& icons) {
        struct Frame { uint32_t offset, commands; };
        Frame original[std::size(slots)]{};
        for (unsigned i=0; i<std::size(slots); ++i) {
            const auto frame = resource+slots[i]+8*(mode-1);
            original[i] = {vm_read32(frame), vm_read32(frame+4)};
        }
        for (unsigned i=0; i<std::size(slots); ++i) {
            const auto frame = resource+slots[i]+8*(mode-1);
            const auto empty = resource+slots[i]+8*9;
            const Frame selected = i<std::size(icons) ? original[icons[i]-1] :
                Frame{vm_read32(empty), vm_read32(empty+4)};
            vm_write32(frame, selected.offset);
            vm_write32(frame+4, selected.commands);
        }
    };
    constexpr unsigned time_attack[] = {2,4,7}; // Controller, timer, local ghost.
    constexpr unsigned arcade[] = {1,2,4,5,6}; // Single Race with one controller.
    constexpr unsigned save[] = {2,3}; // Local records and storage.
    set_frame(3,time_attack);
    set_frame(4,arcade);
    set_frame(8,save);
}

bool compact_main_titles(uint32_t resource)
{
    // The title carousel has a padded array of frames. Pack its visible modes
    // while keeping the original IDs in the menu's navigation and dispatch.
    for (uint32_t offset : main_title_read) {
        if (vm_read32(resource+offset+8) != 0 ||
            vm_read32(resource+offset+12) != 0x203 ||
            vm_read32(resource+offset+16) != 0x19 ||
            vm_read32(resource+offset+36) != 0x49) return false;
    }
    for (unsigned i=0; i<9; ++i)
        vm_write32(resource+0x135cc-8*i, i<std::size(offline_main_modes) ? offline_main_modes[i] : 10);
    for (uint32_t offset : main_title_read) {
        vm_write32(resource+offset+8, 7);   // Push integer.
        vm_write32(resource+offset+12, 1); // Filled in by the integer reader.
        vm_write32(resource+offset+16, 0x2f);
        vm_write32(resource+offset+20, 16); // Skip the original title-only property lookup.
    }
    return true;
}

constexpr uint32_t main_saved_cursor[] = {
    0x13640, 0x13738, 0x1399c, 0x13a10, 0x13a84, 0x13af8, 0x13b6c, 0x13be0,
    0x13c54, 0x13cc8, 0x13d3c, 0x13d60,
};

uint32_t change_main_operand(LoadedMenu& menu, uint32_t offset, uint32_t value)
{
    for (uint32_t saved : main_saved_cursor) {
        if (offset == saved) {
            for (unsigned mode : offline_main_modes) {
                if (value == mode) {
                    menu.selection = mode;
                    return mode;
                }
            }
            menu.selection = offline_main_modes[0];
            return menu.selection;
        }
    }

    for (uint32_t title_read : main_title_read) {
        if (offset != title_read+12 || value != 1) continue;
        for (unsigned i=0; i<std::size(offline_main_modes); ++i)
            if (menu.selection == offline_main_modes[i]) return i+1;
        return 1;
    }

    if (value == 1 && offset == 0x36c0) {
        for (unsigned mode : offline_main_modes) {
            if (mode > menu.selection) {
                const unsigned step = mode - menu.selection;
                menu.selection = mode;
                return step;
            }
        }
    } else if (value == 1 && offset == 0x3684) {
        for (unsigned i = std::size(offline_main_modes); i > 0; --i) {
            const unsigned mode = offline_main_modes[i-1];
            if (mode < menu.selection) {
                const unsigned step = menu.selection - mode;
                menu.selection = mode;
                return step;
            }
        }
    }
    return value;
}
}

void rr7_single_player_swg(ppu_context* ctx)
{
    const auto root = uint32_t(ctx->gpr[3]);
    const auto resource = vm_read32(root+8);
    if (resource < 0x40000000u || resource > 0xbfffffe0u) return;
    // SWG resources can be released for a race and later reloaded at the
    // same guest address. Match the current asset and reapply stock-word
    // edits instead of caching a virtual address as its identity.
    char header[32]{};
    if (uint64_t(resource)+128>ppu_vm_size) return;
    std::memcpy(header,vm_base+resource,sizeof(header));
    if (
        std::memcmp(header, "SWG\0", 4) || header[sizeof(header)-1]) return;
    for (unsigned i = 0; i < std::size(menu_assets); ++i) {
        const auto& asset = menu_assets[i];
        if (loaded_menus[i].resource == resource && std::strcmp(header+8, asset.name))
            loaded_menus[i] = {};
    }
    for (unsigned i = 0; i < std::size(menu_assets); ++i) {
        const auto& asset = menu_assets[i];
        if (uint64_t(resource)+asset.bytecode_end<=ppu_vm_size && !std::strcmp(header+8, asset.name) && vm_read32(resource+0x74) == asset.bytecode_begin &&
            vm_read32(resource+0x7c) == asset.bytecode_end) {
            auto& menu = loaded_menus[i];
            if (menu.resource != resource) menu = {resource, 1};
            if (!i) {
                if (compact_main_titles(resource)) {
                    menu.selection = 1;
                    std::fprintf(stderr, "[RR7 single player] Compact main menu at 0x%08x\n", resource);
                }
                update_main_help_icons(resource);
            }
            // The shortened movie applies only to the name card. The map and
            // flag editors need their opening frames to initialize the cursor.
            if (i==12) {
                if (vm_read32(resource+75280)==55) {
                vm_write32(resource+73188, 71388); vm_write32(resource+73192, 3);
                vm_write32(resource+73196, 71892); vm_write32(resource+73200, 3);
                vm_write32(resource+73204, 72288); vm_write32(resource+73208, 3);
                vm_write32(resource+73212, 72328); vm_write32(resource+73216, 5);
                vm_write32(resource+73220, 72384); vm_write32(resource+73224, 4);
                vm_write32(resource+73228, 72384); vm_write32(resource+73232, 4);
                vm_write32(resource+73236, 72432); vm_write32(resource+73240, 4);
                vm_write32(resource+73244, 72508); vm_write32(resource+73248, 3);
                vm_write32(resource+73252, 72584); vm_write32(resource+73256, 3);
                vm_write32(resource+73260, 73124); vm_write32(resource+73264, 4);
                vm_write32(resource+47132,9);
                vm_write32(resource+47140,12);
                vm_write32(resource+47148,0);
                vm_write32(resource+47156,6);
                vm_write32(resource+75280,13); }
                replace_word(resource,0x9974,6013001,nameHelp);
                replace_word(resource,0x997c,6032001,nameHelp);
            }
            if (i==13) {
                for (unsigned off : {0x237c8u,0x250f9u})
                    if (uint64_t(resource)+off+14<=ppu_vm_size &&
                        !memcmp(vm_base+resource+off,"TEXT006013001",14))
                        memcpy(vm_base+resource+off,"TEXT006099002",13);
            }
            if (i==19) {
                // Enter the native map under the local name editor. At the flag
                // confirmation reuse the original profile commit and autosave.
                replace_word(resource,0xf5e8,1,7);
                // One carousel covers every country. The native flag index is
                // its artwork frame minus one. Group one starts at frame two.
                replace_word(resource,0xf4e8,0,1);
                replace_word(resource,0xf76c,13,60);
                replace_word(resource,0x544c,8,9);
                replace_word(resource,0x5460,0xa1,0x44);
                replace_word(resource,0x85dc,8,7);
                replace_word(resource,0x85f0,0xa1,0x99);
                replace_word(resource,0xf5fc,0xb5,0x99);
                replace_word(resource,0x5360,3,7);
                replace_word(resource,0x5374,0x183,0x99);
                if (vm_read32(resource+0x8628)==0x2e && vm_read32(resource+0x8634)==0x188) {
                    for (unsigned off=0;off<0x70;off+=4)
                        vm_write32(resource+0x8628+off,vm_read32(resource+0x23b0+off));
                    vm_write32(resource+0x8698,0);
                }
            }
            if (i == 1 || i == 2) skip_single_choice_menu(resource, i == 2);
            // Time Attack normal entry has no intermediate decision. Result
            // reporting uses a separate branch and keeps its original movie.
            if (i == 0 || i == 18) load_courses_from_main(resource, i == 0);
            if (i == 17) { restore_main_menu_from_course(resource); initialize_course_preview(resource); }
            if (i == 1) {
                keep_first_mode(resource, 0x1050, 0x194, 0x198);
                set_y(resource, 0x62c, -2000);
                set_y(resource, 0x62e, -2000);
            }
            if (i == 2) {
                keep_first_mode(resource, 0x297c, 0x197, 0x19a);
                // Menu + nMaxMenu selects the authored Menu2 artwork. Keep that
                // frame on entry and return. nSubCursor starts at one here and
                // bounds the saved selection before the stock fallback to row one.
                replace_word(resource, 0x35a8, 0x19a, 0x1aa);
                replace_word(resource, 0x37f4, 2, 1);
                replace_word(resource, 0x1cf4, 2, 1);
                // The Single Time Attack submenu uses its own authored frame.
                set_y(resource, 0x62c, -2000);
                set_y(resource, 0x62e, -2000);
            }
            if (i == 3) {
                constexpr uint32_t stock_decals = 31;
                constexpr uint32_t rows_shown = 9;
                replace_word(resource, 0x908c, 99, stock_decals);
                replace_word(resource, 0x9134, 90, stock_decals-rows_shown);
            }
            if (i==16) check_av_replay_before_play(resource);
            if (i == result_menu) {
                compact_time_attack_results(resource);
                save_recordings_from_results(resource,{0x5048,0x1aa2c,0x2fc30,0x4a4d4,0x5f808,0x772b8});
            }
            if (i == result_popup)
                save_recordings_from_results(resource,{0x763c,0x1d500,0x34c58,0x4a8dc,0x5ffe8,
                    0x757f0,0x8b1b4,0xa0718,0xb61f4,0xcba54});
            if (i == result_popup)
                remap_time_attack_result_actions(resource, {0x7a60, 0x1d924, 0x3507c, 0x4ad00, 0x6040c,
                                                            0x75c14, 0x8b5d8, 0xa0b3c, 0xb6618, 0xcbe78});
            if (i == controller_menu) open_controller_presets(resource);
            if (i == 15) {
                // Only the first Stats page. Use matching label/value transforms
                // from its first three rows while retaining each statistic's ID.
                replace_word(resource, 0xd28c, 0x2e, 0x29);
                replace_word(resource, 0xd3fc, 0x45, 0x40);
                replace_word(resource, 0xd2dc, 0x33, 0x2a);
                replace_word(resource, 0xd44c, 0x4a, 0x41);
                replace_word(resource, 0xd2ec, 0x34, 0x2b);
                replace_word(resource, 0xd45c, 0x4b, 0x42);
            }
            if (i == sidebar_menu) compact_side_bar(resource);
            if (i==14) replace_word(resource,0x1598,10,0xffffffffu);
            if (i==options_sequence) {
                replace_word(resource,0xbeec,0x5f,0xba);
                replace_word(resource,0xda0c,3,1);
            }
            // Keep the stock Options chrome and hide the retired Rating Filter list.
            if (i == graphics_menu) {
                set_y(resource, 0x765, -2000);
                // Both authored MsgAreaText states use the custom page's help strip.
                replace_word(resource, 0x8ec8, 6002033, 6008005);
                replace_word(resource, 0x8ed0, 6008006, 6008005);
            }
            if (i == race_menu) {
                // Keep the original four frame IDs and the local ghost actions.
                // Use the native three-row frame and move the remaining clips
                // into the gap left by the Global Rankings row.
                replace_word(resource, 0xdc68, 1, 0xffffffffu);
                replace_word(resource, 0x423b8, 0xf8, 0x106);
                replace_word(resource, 0x423cc, 0x998, 0xa15);
                replace_word(resource, 0x4241c, 0x99c, 0xa15);
                replace_word(resource, 0x423dc, 0x999, 0x998);
                replace_word(resource, 0x423fc, 0x9a3, 0x999);
                replace_word(resource, 0x4242c, 0x99d, 0x99c);
                replace_word(resource, 0x4243c, 0x9a4, 0x99d);
            }
            return;
        }
    }
}

void rr7_single_player_string(ppu_context* ctx)
{
    const auto resource = loaded_menus[race_menu].resource;
    if (!resource) return;
    switch (uint32_t(ctx->gpr[9]) - resource) {
    case 0x10f18: ghost_cursor = 0; break;
    case 0xc4a4: ghost_cursor = 1; break;
    case 0xc52c: ghost_cursor = 2; break;
    case 0xc5b4: ghost_cursor = 3; break;
    case 0xc5f4: ghost_cursor = 4; break;
    }
}

bool rr7_skip_hidden_row(ppu_context* ctx, bool down)
{
    const auto pc = vm_read32(ctx->gpr[3]+0x14);
    const auto controller = loaded_menus[controller_menu].resource;
    if (controller && pc-controller == (down ? 0x7580u : 0x729cu)) return true;
    const auto race = loaded_menus[race_menu].resource;
    if (!race || ghost_cursor != (down ? 1u : 3u) ||
        pc-race != (down ? 0xd220u : 0xd284u)) return false;
    ghost_cursor = 2;
    return true;
}

void rr7_single_player_push(ppu_context* ctx)
{
    const auto value = uint32_t(ctx->gpr[3]);
    // The integer reader leaves the address of this operand in r9.
    const auto operand = uint32_t(ctx->gpr[9]);
    for (unsigned i = 0; i < std::size(menu_assets); ++i) {
        auto& menu = loaded_menus[i];
        const auto& asset = menu_assets[i];
        const auto offset = operand - menu.resource;
        if (!menu.resource || offset < asset.bytecode_begin || offset >= asset.bytecode_end) continue;
        if (!i) {
            ctx->gpr[3] = change_main_operand(menu, offset, value);
        } else if (i==16 && offset==0x2a60 && value==6) {
            avPlayProbe=true;
        } else if (i==16 && offset==0x2a7c && value==1) {
            avPlayProbe=false;
            std::lock_guard lock(guard);
            noReplay=false;
        } else if (i==16 && offset==0x7ec0 && value==9) {
            ctx->gpr[3]=0;
            if (avPlayProbe) { avPlayProbe=false; openReplayPicker(); }
        } else if (i==options_sequence && value==1 && (offset==0xd124 || offset==0xd19c || offset==0xd214)) {
            std::lock_guard lock(guard);
            editorEntered=millis();
            editorCancel=lastCancel;
            editorKind=offset==0xd124 ? 1 : offset==0xd19c ? 2 : 3;
        } else if ((i==20 && (offset==0x4170 || offset==0x20c || offset==0x300)) ||
                   (i==21 && (offset==0x1728 || offset==0x30d0))) {
            std::lock_guard lock(guard);
            if (editorCancel) waitRelease=true;
            editorCancel=false;
            editorKind=0;
        } else if (i==19 && (offset==0xf5e8 || offset==0x5360) && value==7) {
            std::lock_guard lock(guard);
            firstName=true;
            lastSeen=0;
        } else if (i==12 && offset==0x2194 && value==1) {
            std::lock_guard lock(guard);
            if (nameBack) {
                nameBack=lastCancel=editorCancel=false;
                editorKind=0;
                closing=waitRelease=true;
                nameCancelUntil=millis()+350;
            }
        } else if (i==options_sequence && value==1 && (offset==0xbef4 || offset==0xbd48)) {
            requested_save_page.store(offset==0xbef4);
        } else if (i==17 && offset==0x12838 && value==2) {
            // Only the direct Arcade/Time Attack return executes this fragment.
            call_guest(ctx,func_001AAF28,1);
            std::fprintf(stderr,"[RR7 course] Back cue\n");
        } else if (i == 2 && value == 2) {
            // Single Time Attack keeps Course and Machine only. A saved
            // return to its online rankings submenu starts on that row too.
            if (offset == 0x1cf4 || offset == 0x37bc || offset == 0x37f4) ctx->gpr[3] = 1;
        } else if (i == 3) {
            // The stock decals are IDs 1â€“31. ID 32 is the first DLC slot.
            if (offset == 0x15a8c && value == 100) ctx->gpr[3] = 32;
            if (offset == 0x15c60 && value == 99) {
                ctx->gpr[3] = 31;
                std::fprintf(stderr, "[RR7 single player] Decal selection capped at 31 stock entries\n");
            }
        } else if (i == 4 && offset == 0x2f54 && value == 4) {
            // Keep Save Data and Delete Data. Send and Receive require PSN.
            ctx->gpr[3] = 2;
        }
        return;
    }
}
