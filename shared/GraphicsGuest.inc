// Included by the generated text lookup and SWG dispatch hooks.
uint16_t menu_glyph(unsigned char ch)
{
    if (ch == ' ') return 1;
    if (ch >= 'A' && ch <= 'Z') return 2 + ch-'A';
    if (ch >= 'a' && ch <= 'z') return 28 + ch-'a';
    if (ch >= '0' && ch <= '9') return 54 + ch-'0';
    if (ch >= '!' && ch <= '/') return 64 + ch-'!';
    if (ch >= ':' && ch <= '@') return 79 + ch-':';
    if (ch >= '[' && ch <= '`') return 86 + ch-'[';
    if (ch >= '{' && ch <= '~') return 92 + ch-'{';
    return 84; // Question-mark glyph.
}

uint32_t menu_text_bytes(std::string_view text, bool scrolling = false)
{
    return uint32_t(2*(1 + scrolling + text.size() + 2));
}

uint32_t write_game_text(uint32_t position, std::string_view text, bool scrolling)
{
    vm_write16(position, 0); // Latin font bank.
    position += 2;
    if (scrolling) {
        vm_write16(position, 0xfffc); // Opening control code used by stock BGM descriptions.
        position += 2;
    }
    for (unsigned char ch : text) {
        vm_write16(position, ch == '\n' ? 0xfffe : menu_glyph(ch));
        position += 2;
    }
    vm_write16(position, 0);
    vm_write16(position+2, 0);
    return position+4;
}
uint64_t call_guest(ppu_context* caller, void (*entry)(ppu_context*), uint32_t argument)
{
    ppu_context call = *caller;
    call.gpr[1] -= 0x80;
    vm_write64(call.gpr[1], caller->gpr[1]);
    call.gpr[3] = argument;
    auto pending = g_trampoline_fn;
    g_trampoline_fn = nullptr;
    entry(&call);
    while (g_trampoline_fn) {
        auto next = g_trampoline_fn;
        g_trampoline_fn = nullptr;
        next(&call);
    }
    g_trampoline_fn = pending;
    return call.gpr[3];
}
