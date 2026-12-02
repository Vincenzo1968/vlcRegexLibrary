#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "vlc_regex_parser.h"

int main(void)
{
    RegexAstResult res;
    RegexError err;

    /* 1. Binary pattern with embedded NUL byte */
    assert(vlcregex_parse("a\0b", 3, &res, &err) == 1);
    assert(res.root != NULL);
    vlcregex_ast_free(&res);

    /* 2. (?J) + multiple namedGroups + resolved groupId on \k<m> */
    assert(vlcregex_parse("(?J)(?<m>a)(?<m>b)\\k<m>", 23, &res, &err) == 1);
    assert(res.groupCount == 2);
    assert(res.namedGroupCount == 1);
    assert(strcmp(res.namedGroups[0].name, "m") == 0);
    assert(res.namedGroups[0].count == 2);
    assert(res.namedGroups[0].groupIds[0] == 1 && res.namedGroups[0].groupIds[1] == 2);
    vlcregex_ast_free(&res);

    /* 3. Normalized codepoint on \x{1F600} and \o{101} */
    assert(vlcregex_parse("\\x{1F600}", 9, &res, &err) == 1);
    assert(res.root->hasCodepoint == 1 && res.root->codepoint == 0x1F600U);
    vlcregex_ast_free(&res);

    assert(vlcregex_parse("\\o{101}", 7, &res, &err) == 1);
    assert(res.root->hasCodepoint == 1 && res.root->codepoint == 0101U);
    vlcregex_ast_free(&res);

    /* 4. Silent error reporting in RegexError */
    assert(vlcregex_parse("(?(2)x)(a)", 10, &res, &err) == 0);
    assert(err.hasError == 1 && err.message[0] != '\0');

    printf("test_libvlcregex OK\n");
    return 0;
}
