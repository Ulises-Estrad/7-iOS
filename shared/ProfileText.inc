static bool lookup_player_name(ppu_context* ctx)
{
    const auto id = uint32_t(ctx->gpr[4]);
    // These templates share the system font's dynamic name renderer.
    // Use the stock menu font for the sidebar, greetings and race results.
    struct NameMessage { uint32_t id; const char* prefix; const char* suffix; };
    constexpr NameMessage messages[] = {
        {5002003, "", ""},
        {8001001, "Hello, ", ".\nWelcome to Ridge State. \nHere are your current statistics."},
        {8003001, "Hello, ", ".\nWelcome to Time Attack.\nHere are your current statistics."},
        {14008025, "", ""},
        {8001002, "Welcome back, ", ".\nHere are your race results."},
    };
    unsigned index = 0;
    while (index < std::size(messages) && messages[index].id != id) ++index;
    if (index == std::size(messages)) return false;
    static std::mutex allocation_lock;
    static uint32_t addresses[std::size(messages)]{};
    std::lock_guard lock(allocation_lock);
    static unsigned revisions[std::size(messages)]{};
    static std::string rendered[std::size(messages)];
    auto& address = addresses[index];
    char name[17]{};
    const unsigned revision=nameRevision.load();
    if (address && revisions[index]==revision) { ctx->gpr[3]=address; return true; }
    SevenPlayerName(name, sizeof(name));
    const auto& text = messages[index];
    if (!address) {
        const std::string longest=std::string(text.prefix)+std::string(16,'W')+text.suffix;
        address=uint32_t(call_guest(ctx,func_003FF7B4,menu_text_bytes(longest)));
        if (!address) return false;
    }
    if (rendered[index]!=name) {
        write_game_text(address,std::string(text.prefix)+name+text.suffix,false);
        rendered[index]=name;
    }
    revisions[index]=revision;
    ctx->gpr[3] = address;
    return true;
}

/* Substitute the recipient in the stock invitation glyph stream. The program
   otherwise sends the placeholder through a different font for player names. */
static bool lookup_ufra_invitation(ppu_context* ctx)
{
    // Both the Single Event mail and the later Final State GP invitation
    // have a local recipient. Other UFRA messages use 0xff9c for event
    // and sponsor names, so they must retain the guest formatter.
    constexpr uint32_t invitation_ids[] = {8009005, 8009008};
    const auto id = uint32_t(ctx->gpr[4]);
    unsigned slot = 0;
    while (slot < std::size(invitation_ids) && invitation_ids[slot] != id) ++slot;
    constexpr uint16_t recipient = 0xff9c;
    static thread_local bool reading_stock = false;
    if (slot == std::size(invitation_ids) || reading_stock) return false;

    reading_stock = true;
    const uint32_t original = uint32_t(call_guest(ctx, func_0013A6E4, uint32_t(ctx->gpr[3])));
    reading_stock = false;
    if (!original || uint64_t(original)+4096>ppu_vm_size || vm_read16(original) != 0) return false;

    char name[17]{};
    SevenPlayerName(name, sizeof(name));
    if (!name[0]) return false;
    std::vector<uint16_t> glyphs{0};
    unsigned replacements = 0;
    for (unsigned i = 1; i < 2048; ++i) {
        const uint16_t glyph = vm_read16(original + i*2);
        if (!glyph) {
            glyphs.push_back(0);
            glyphs.push_back(0);
            break;
        }
        if (glyph == recipient) {
            ++replacements;
            for (const char* ch = name; *ch; ++ch)
                glyphs.push_back(menu_glyph(static_cast<unsigned char>(*ch)));
        } else glyphs.push_back(glyph);
    }
    if (replacements != 1 || glyphs.size()<3 || glyphs.back() != 0) return false;

    static std::mutex mutex;
    // The guest keeps pointers for the lifetime of each message.
    static uint32_t addresses[std::size(invitation_ids)]{};
    static std::vector<uint16_t> cache[std::size(invitation_ids)];
    auto& address = addresses[slot];
    auto& cached = cache[slot];
    std::lock_guard lock(mutex);
    if (!address) {
        address = uint32_t(call_guest(ctx, func_003FF7B4, 2*(2048+sizeof(name)+1)));
        if (!address) return false;
    }
    if (cached != glyphs) {
        for (size_t i = 0; i < glyphs.size(); ++i)
            vm_write16(address + uint32_t(2*i), glyphs[i]);
        cached = std::move(glyphs);
    }
    ctx->gpr[3] = address;
    return true;
}
