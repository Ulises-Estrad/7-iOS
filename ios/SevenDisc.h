#pragma once
#include <string.h>
// The original disc stores uppercase ISO names, while some guest calls
// supply a mixed-case basename. These are flat, read-only media files.
// Never redirect the HDD, saves, Net Disc titles or a nested path.
static inline int seven_disc_filename(char *host) {
    if (!host) return 0;
    char *leaf=strstr(host,"/PS3_GAME/USRDIR/");
    if (!leaf) return 0;
    leaf+=sizeof("/PS3_GAME/USRDIR/")-1;
    const char *names[]={"GAME_DJ.NUB","BGM.NUB","TITLE.PAM","TITLE2.PAM",
        "MENU.PAM","AURORAVISION.PAM","E3.PAM","ENDING.PAM","INTRO.PAM","RR7.DAT"};
    for (unsigned i=0;i<sizeof(names)/sizeof(*names);i++) {
        const char *name=names[i];
        unsigned j=0;
        for (;name[j] && leaf[j];j++) {
            char c=leaf[j];
            if (c>='a' && c<='z') c-='a'-'A';
            if (c!=name[j]) break;
        }
        if (!name[j] && !leaf[j]) {
            memcpy(leaf,name,j);
            return 1;
        }
    }
    return 0;
}
