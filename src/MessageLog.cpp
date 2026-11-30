/* inc-5hv9h: INCURSION_MESSAGE_LOG, set and non-empty, makes every message the
   game adds to the message window land in <IncursionDirectory>logs/messages.log,
   one per line: "<game turn>\t<text>". tools/headless.sh sets it; a player's
   build leaves it unset and writes nothing. Checks read this file for message
   text instead of screen dumps. */
#include "Incursion.h"
#include <cstdlib>
#include <cstdio>
#include <string>

void MessageLogWrite(const char *msg)
{
    static FILE *f = NULL;
    const char *e = getenv("INCURSION_MESSAGE_LOG");
    if (!e || !*e || !msg)
        return;
    if (!f) {
        char path[1024];
        snprintf(path, sizeof(path), "%slogs/messages.log",
                 (const char*)T1->IncursionDirectory);
        f = fopen(path, "a");
    }
    if (!f)
        return;
    /* Drop the text codes (color -1..-15, LITERAL_CHAR plus 2 bytes, wrap
       codes) so the line reads as a player sees it. */
    std::string t;
    for (const char *c = msg; *c; c++) {
        if (*c == LITERAL_CHAR) {
            if (c[1] && c[2])
                c += 2;
            else
                break;
        } else if (*c < 0)
            continue;
        else if (*c == '\n' || *c == '\r')
            t += ' ';
        else
            t += *c;
    }
    if (t.find_first_not_of(' ') == std::string::npos)
        return; /* nothing a player sees */
    fprintf(f, "%ld\t%s\n", theGame ? (long)theGame->Turn : 0L, t.c_str());
    fflush(f);
}
