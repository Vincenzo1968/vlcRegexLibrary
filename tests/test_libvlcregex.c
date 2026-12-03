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

    /* 5. A "{" that does not form a quantifier is a literal character */
    assert(vlcregex_parse("a{x}", 4, &res, &err) == 1);
    vlcregex_ast_free(&res);
    assert(vlcregex_parse("${var}{{name}}", 14, &res, &err) == 1);
    vlcregex_ast_free(&res);
    assert(vlcregex_parse("a{2}{3}", 7, &res, &err) == 0);

    /* 6. \K is an assertion-like atom: valid anywhere, not quantifiable */
    assert(vlcregex_parse("a\\K", 3, &res, &err) == 1);
    vlcregex_ast_free(&res);
    assert(vlcregex_parse("\\Kb", 3, &res, &err) == 1);
    vlcregex_ast_free(&res);
    assert(vlcregex_parse("\\K\\K", 4, &res, &err) == 1);
    vlcregex_ast_free(&res);
    assert(vlcregex_parse("a\\K+", 4, &res, &err) == 0);

    /* 7. Lookarounds can be quantified */
    assert(vlcregex_parse("(?=a)+", 6, &res, &err) == 1);
    vlcregex_ast_free(&res);
    assert(vlcregex_parse("(?<!a){2,3}", 11, &res, &err) == 1);
    vlcregex_ast_free(&res);

    /* 8. \10 and higher without enough groups: an octal escape */
    assert(vlcregex_parse("\\101", 4, &res, &err) == 1);
    assert(res.root->type1 == AST_OCTAL);
    vlcregex_ast_free(&res);
    assert(vlcregex_parse("\\1012", 5, &res, &err) == 0);

    printf("test_libvlcregex OK\n");
    return 0;
}
