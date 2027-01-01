#include "SevenDisc.h"
#include <assert.h>
#include <stdio.h>

int main(void) {
    char names[][128]={"Test.app/data/PS3_GAME/USRDIR/Game_DJ.nub",
        "Test.app/data/PS3_GAME/USRDIR/menu.pam","Test.app/data/PS3_GAME/USRDIR/title.pam"};
    const char *expected[]={"Test.app/data/PS3_GAME/USRDIR/GAME_DJ.NUB",
        "Test.app/data/PS3_GAME/USRDIR/MENU.PAM","Test.app/data/PS3_GAME/USRDIR/TITLE.PAM"};
    for(unsigned i=0;i<3;i++) {
        assert(seven_disc_filename(names[i]) && !strcmp(names[i],expected[i]));
        assert(seven_disc_filename(names[i]) && !strcmp(names[i],expected[i]));
    }
    char hdd[]="/Documents/dev_hdd0/game/BLJS10001/USRDIR/Game_DJ.nub";
    char music[]="/Game.app/data/Net Disc 2/song.wav";
    char nested[]="/Game.app/data/PS3_GAME/USRDIR/sub/menu.pam";
    assert(!seven_disc_filename(hdd) && !seven_disc_filename(music) && !seven_disc_filename(nested));
    assert(!seven_disc_filename(NULL));
    puts("PASS case-sensitive disc lookup; other mounts unchanged");
}
