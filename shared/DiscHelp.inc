// The disc selector uses its own scrolling help entry. Track names,
// location labels and the AV Player's current track have separate IDs.
static bool lookup_disc_help(ppu_context* ctx)
{
    const unsigned id=uint32_t(ctx->gpr[4]);
    if (id!=3003007u && id!=6005014u) return false;
    static std::mutex help_mutex;
    static uint32_t labels[2];
    uint32_t& help=labels[id==6005014u];
    std::lock_guard<std::mutex> lock(help_mutex);
    if (!help) {
        const std::string_view text=id==6005014u
            ? "Choose Disc 1 for the original songs, Net Disc 2 for additional songs, or Super Shuffle for both."
            : "Play the additional songs on Net Disc 2.";
        help=uint32_t(call_guest(ctx,func_003FF7B4,menu_text_bytes(text,true)));
        if (!help) return false;
        write_game_text(help,text,true);
    }
    ctx->gpr[3]=help;
    return true;
}
