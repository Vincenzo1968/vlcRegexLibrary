/*
   Copyright (C) 2013-2026 Vincenzo Lo Cicero
   Author: Vincenzo Lo Cicero.
   e-mail: vincenzolocicero68@gmail.com

   This file is part of entore.

   entore is free software: you can redistribute it and/or modify
   it under the terms of the GNU General Public License as published by
   the Free Software Foundation, either version 3 of the License, or
   (at your option) any later version.
*/

%code top {
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic ignored "-Wunused-but-set-variable"
#endif
}

%define api.pure full
%locations
%define parse.lac full
%define parse.error verbose

%{
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>
#include <stdarg.h>
#include <errno.h>
#include "ast.h"
#include "parser.h"
#include "lexer.h"

int yylex(YYSTYPE *yylval_param, YYLTYPE *yylloc_param, yyscan_t yyscanner);
void yyerror(YYLTYPE *locp, void *scanner, nodeType **pTree, char const *szInput, int *countGroups, char const *msg);

static int push_frame(MyLexParam *p, int isBranchReset, int curGroups)
{
	if (p->flagsDepth >= p->flagsCap)
	{
		int newCap = (p->flagsCap == 0) ? 16 : p->flagsCap * 2;
		GroupFrame *tmp = (GroupFrame *)realloc(p->flagsStack, (size_t)newCap * sizeof(GroupFrame));
		if (!tmp)
			return 0;
		p->flagsStack = tmp;
		p->flagsCap = newCap;
	}
	p->flagsStack[p->flagsDepth].dupNames = p->dupNames;
	p->flagsStack[p->flagsDepth].isBranchReset = isBranchReset;
	p->flagsStack[p->flagsDepth].branchBase = curGroups;
	p->flagsStack[p->flagsDepth].branchMax = curGroups;
	p->flagsDepth++;
	return 1;
}

static void pop_frame(MyLexParam *p, int *countGroups)
{
	if (p->flagsDepth > 0)
	{
		GroupFrame f = p->flagsStack[--p->flagsDepth];
		p->dupNames = f.dupNames;
		if (f.isBranchReset && *countGroups < f.branchMax)
			*countGroups = f.branchMax;
	}
}

static void on_branch_or(MyLexParam *p, int *countGroups)
{
	if (p->flagsDepth > 0)
	{
		GroupFrame *top = &p->flagsStack[p->flagsDepth - 1];
		if (top->isBranchReset)
		{
			if (*countGroups > top->branchMax)
				top->branchMax = *countGroups;
			*countGroups = top->branchBase;
		}
	}
}
static int register_named_group(MyLexParam *pParam, char *name, int groupNum, char *errBuf, size_t errSize)
{
	HashTable *pDati = NULL;
	HashTable **ht = pParam->pHT_NamedGroups;
	if (groupNum >= pParam->groupNamesCap)
	{
		int newCap = (pParam->groupNamesCap == 0) ? 16 : pParam->groupNamesCap;
		char **tmp;
		while (newCap <= groupNum)
			newCap *= 2;
		tmp = (char **)realloc(pParam->groupNames, (size_t)newCap * sizeof(char *));
		if (!tmp)
		{
			snprintf(errBuf, errSize, "out of memory.\n");
			return 0;
		}
		memset(tmp + pParam->groupNamesCap, 0, (size_t)(newCap - pParam->groupNamesCap) * sizeof(char *));
		pParam->groupNames = tmp;
		pParam->groupNamesCap = newCap;
	}
	if (pParam->groupNames[groupNum] != NULL)
	{
		if (strcmp(pParam->groupNames[groupNum], name) != 0)
		{
			snprintf(errBuf, errSize, "group %d already bound to '%s'.\n", groupNum, pParam->groupNames[groupNum]);
			return 0;
		}
		return 1;
	}
	if (ht && htFind(ht, name, &pDati) != -1 && !pParam->dupNames)
	{
		snprintf(errBuf, errSize, "duplicate group name '%s' without (?J).\n", name);
		return 0;
	}
	if (ht && htFind(ht, name, &pDati) == -1 && !htInsert(ht, name, "", ""))
	{
		snprintf(errBuf, errSize, "out of memory.\n");
		return 0;
	}
	pParam->groupNames[groupNum] = arenaStrdup(&pParam->arena, name);
	return pParam->groupNames[groupNum] != NULL;
}

static void apply_dupnames_flag(int *pDupNames, const char *s)
{
	int neg = 0;
	for (; s && *s; s++)
	{
		if (*s == '-')
			neg = 1;
		else if (*s == 'J')
			*pDupNames = neg ? 0 : 1;
	}
}

static int parse_cond_r_group(const char *s)
{
	long n;
	char *endp = NULL;
	if (!s || s[0] != 'R' || s[1] < '1' || s[1] > '9')
		return 0;
	n = strtol(s + 1, &endp, 10);
	return (!endp || *endp != '\0' || n <= 0 || n > INT_MAX) ? 0 : (int)n;
}
static int is_valid_flags(const char *s)
{
	int i = 0, seen_dash = 0, before_dash = 0, after_dash = 0;
	if (!s || !s[0])
		return 0;
	while (s[i])
	{
		char c = s[i++];
		if (c == '-')
		{
			if (seen_dash)
				return 0;
			seen_dash = 1;
		}
		else if (c == 'i' || c == 'm' || c == 's' || c == 'x' || c == 'U' || c == 'J')
		{
			if (seen_dash)
				after_dash++;
			else
				before_dash++;
		}
		else
			return 0;
	}
	return (!seen_dash || after_dash > 0) && (before_dash + after_dash > 0);
}

static char *build_backtrack_verb(const char *verb, const char *name)
{
	static const char *verbs[] = {"ACCEPT", "FAIL", "F", "COMMIT", "PRUNE", "SKIP", "THEN", "MARK"};
	int bFound = 0;
	char *result;
	size_t i;
	for (i = 0; i < sizeof(verbs) / sizeof(verbs[0]); i++)
		if (strcmp(verb, verbs[i]) == 0)
			bFound = 1;
	if (!bFound || (!name && strcmp(verb, "MARK") == 0) || (name && (!name[0] || strchr(name, ')') || strlen(name) > 255)))
		return NULL;
	result = (char *)malloc(strlen(verb) + (name ? strlen(name) : 0) + 2);
	if (result)
		sprintf(result, "%s%s%s", verb, name ? ":" : "", name ? name : "");
	return result;
}

static nodeType *make_reprange(void *scanner, nodeType **pTree, char const *szInput, int *countGroups,
							   int kind, int minVal, YYLTYPE *minLoc, int maxVal, YYLTYPE *maxLoc, nodeType *atom)
{
	MyLexParam *pParam = yyget_extra(scanner);
	Valore val1, val2;
	UNUSED(maxLoc);
	nodeType *p1, *p2;
	if (minVal < 0 || minVal > 65535 || (maxVal >= 0 && (maxVal > 65535 || minVal > maxVal)))
	{
		yyerror(minLoc, scanner, pTree, szInput, countGroups, "invalid repetition bounds.\n");
		return NULL;
	}
	val1.iVal = minVal;
	val2.iVal = maxVal;
	p1 = con(&pParam->arena, AST_INTEGER, val1);
	p2 = con(&pParam->arena, AST_INTEGER, val2);
	return (p1 && p2) ? opr(&pParam->arena, kind, 3, p1, p2, atom) : NULL;
}
%}
%union {
	char *strValue;
	char cValue;
	char utf8Value[5];
	int iValue;
	nodeType *nPtr;
};

%destructor { UNUSED($$); } <nPtr>
%destructor { free($$); } <strValue>

%token T_KW_ABSOLUTE T_KW_ALERT T_KW_ALPHABETIC T_KW_ALPHANUMERIC T_KW_AND T_KW_ANY T_KW_AN T_KW_A T_KW_ASCII
%token T_KW_ASSIGNED T_KW_AT T_KW_ATOMIC T_KW_BACKREFERENCE T_KW_BACKSPACE T_KW_BACKTRACKING T_KW_BEEN
%token T_KW_BELONGING T_KW_BETWEEN T_KW_BLOCK T_KW_BOUNDARY T_KW_BRACKET T_KW_BRANCH T_KW_BY T_KW_CALL
%token T_KW_CAPTURING T_KW_CARRIAGE T_KW_CHARACTER T_KW_CHARACTERS T_KW_CLOSING T_KW_CODE T_KW_COMBINED
%token T_KW_COMBINES T_KW_COMBINING T_KW_CONDITION T_KW_CONNECTOR T_KW_CONTROL T_KW_CORRESPONDING
%token T_KW_CURRENCY T_KW_DASH T_KW_DEFINE T_KW_DIGIT T_KW_ELSE T_KW_EMPTY T_KW_ENCLOSES T_KW_ENCODING
%token T_KW_END T_KW_ENTIRE T_KW_ESCAPE T_KW_EXCEPT T_KW_EXCLUDING T_KW_EXISTS T_KW_EXPRESSION T_KW_EXTRA
%token T_KW_FEED T_KW_FLAGS T_KW_FOLLOWED T_KW_FOR T_KW_FORM T_KW_FORMATTING T_KW_FROM T_KW_GROUP T_KW_HAS
%token T_KW_HEXADECIMAL T_KW_HORIZONTAL T_KW_HYPHEN T_KW_IDEOGRAPH T_KW_IDEOGRAPHIC T_KW_IF T_KW_IN
%token T_KW_INDICATOR T_KW_INTENDED T_KW_INVISIBLE T_KW_IS T_KW_IT T_KW_KIND T_KW_LANGUAGE T_KW_LATIN1
%token T_KW_LAZY T_KW_LEAST T_KW_LETTER_LIKE T_KW_LETTER T_KW_LINE T_KW_LOWERCASE T_KW_MARKS T_KW_MATCH
%token T_KW_MATH T_KW_MODIFIER T_KW_MORE T_KW_NAME T_KW_NEITHER T_KW_NEWLINE T_KW_NINE T_KW_NON_ALPHANUMERIC
%token T_KW_NON_ALPHABETIC T_KW_NON_ASCII T_KW_NON_CAPTURING T_KW_NON_CONTROL T_KW_NON_HEXADECIMAL
%token T_KW_NON_LOWERCASE T_KW_NON_NUMERIC T_KW_NON_PRINTABLE T_KW_NON_PUNCTUATION T_KW_NON_UPPERCASE
%token T_KW_NON_VISIBLE T_KW_NOR T_KW_NOT T_KW_NO T_KW_NULL T_KW_NUMBER T_KW_NUMBERS T_KW_NUMERIC T_KW_OCTAL
%token T_KW_OF T_KW_ONE T_KW_ONLY T_KW_ON T_KW_OPENING T_KW_OR T_KW_OTHER T_KW_PARAGRAPH T_KW_PERL T_KW_POINT
%token T_KW_POINTS T_KW_POSITION T_KW_POSSESSIVE T_KW_POSIX T_KW_PRECEDED T_KW_PRINTABLE T_KW_PRIVATE
%token T_KW_PUNCTUATION T_KW_QUOTE T_KW_RECURSION T_KW_RELATIVE T_KW_REPETITIONS T_KW_REPRESENTABLE
%token T_KW_RESERVED T_KW_RESET T_KW_RETURNED T_KW_RETURN T_KW_SCRIPT T_KW_SCRIPTS T_KW_SEPARATOR
%token T_KW_SEQUENCE T_KW_SET T_KW_SINGLE T_KW_SPACE T_KW_SPECIAL T_KW_START T_KW_STRING T_KW_SUBSCRIPT
%token T_KW_SUPERSCRIPT T_KW_SURROGATES T_KW_SYMBOL T_KW_SYMBOLS T_KW_TAB T_KW_TAKES T_KW_TAKING T_KW_THAN
%token T_KW_THAT T_KW_THEN T_KW_THE T_KW_TITLECASE T_KW_TO T_KW_UNDERSCORE T_KW_UNICODE T_KW_UNIT
%token T_KW_UNIVERSAL T_KW_UNUSED T_KW_UP T_KW_UPPERCASE T_KW_USED T_KW_USE T_KW_UTF16 T_KW_VARIANT
%token T_KW_VARIANTS T_KW_VERTICAL T_KW_VISIBLE T_KW_WHICH T_KW_WHITESPACE T_KW_WITHOUT T_KW_WITH
%token T_KW_WORD T_KW_ZERO T_KW_ANOTHER T_KW_ARE T_KW_AS T_KW_BE T_KW_BOTH T_KW_UNKNOWN
%token <iValue> T_REL_INTEGER
%token T_LPAREN T_RPAREN T_BEGIN_NEG_SET T_BEGIN_POS_SET T_END_SET T_COMMA T_COLON T_DIV T_APICE
%token <utf8Value> T_CHAR
%token <iValue> T_INTEGER
%token <strValue> T_STRING T_OCTAL_STR T_OCTAL_BRACE_STR T_HEX T_UNICODE_SCRIPT T_UNICODE_BLOCK

%type <nPtr> string char posix_char any unicode_any unicode_prop backref nul octal hex unicode
%type <nPtr> goal re branch simple_re concatenation basic_re star plus question reprange inline_flags
%type <nPtr> anchor lookaround group elementary_re set positive_set negative_set set_items set_item range_endpoint range
%type <strValue> group_name
%type <nPtr> conditional cond_head

%lex-param {void *scanner}
%parse-param {void *scanner}
%parse-param {nodeType **pTree}
%parse-param {char const *szInput}
%parse-param {int *countGroups}

%%
goal:			re
				{
					MyLexParam *pParam = yyget_extra(scanner);
					RefLocation where;
					char szError[1024];
					if (!frCheck(&pParam->fwdRefs, *countGroups, pParam->pHT_NamedGroups, &where, szError, sizeof(szError)))
					{
						YYLTYPE location;
						location.first_line = location.last_line = where.line;
						location.first_column = where.firstColumn;
						location.last_column = where.lastColumn;
						yyerror(&location, scanner, pTree, szInput, countGroups, szError);
						$$ = NULL;
						YYABORT;
					}
					*pTree = $1;
					$$ = NULL;
				}
				;

re:
				branch { $$ = $1; }
				| re T_KW_OR { on_branch_or(yyget_extra(scanner), countGroups); } branch
				{
					$$ = opr(&yyget_extra(scanner)->arena, AST_OR, 2, $1, $4);
				}
				| T_KW_EMPTY T_KW_LINE
				{
					Valore val;
					val.iVal = 1;
					$$ = con(&yyget_extra(scanner)->arena, AST_VOID_LINE, val);
				}
				| T_KW_AT T_KW_THE T_KW_START T_KW_AND T_KW_END T_KW_OF T_KW_THE T_KW_LINE T_COLON simple_re
				{
					$$ = opr(&yyget_extra(scanner)->arena, AST_BEGIN_END, 1, $10);
				}
				| T_KW_AT T_KW_THE T_KW_START T_KW_OF T_KW_THE T_KW_LINE T_COLON simple_re
				{
					$$ = opr(&yyget_extra(scanner)->arena, AST_BEGIN, 1, $8);
				}
				| T_KW_AT T_KW_THE T_KW_END T_KW_OF T_KW_THE T_KW_LINE T_COLON simple_re
				{
					$$ = opr(&yyget_extra(scanner)->arena, AST_END, 1, $8);
				}
				;

branch:
				T_KW_EMPTY
				{
					Valore val;
					val.iVal = 0;
					$$ = con(&yyget_extra(scanner)->arena, AST_EMPTY, val);
				}
				| simple_re { $$ = $1; }
				;

simple_re:
				concatenation { $$ = $1; }
				| basic_re { $$ = $1; }
				;

concatenation:
				simple_re basic_re
				{
					$$ = opr(&yyget_extra(scanner)->arena, AST_CONCATENATION, 2, $1, $2);
				}
				| simple_re T_KW_FOLLOWED T_KW_BY basic_re
				{
					$$ = opr(&yyget_extra(scanner)->arena, AST_CONCATENATION, 2, $1, $4);
				}
				;

basic_re:		elementary_re { $$ = $1; }
				| star { $$ = $1; }
				| plus { $$ = $1; }
				| question { $$ = $1; }
				| reprange { $$ = $1; }
				| anchor { $$ = $1; }
				| inline_flags { $$ = $1; }
				;
cond_head:
				T_KW_RELATIVE T_KW_GROUP T_REL_INTEGER
				{
					Valore val;
					if ($3 == 0 || ($3 < 0 && -$3 > *countGroups))
					{
						yyerror(&@3, scanner, pTree, szInput, countGroups, "invalid relative group reference.\n");
						YYABORT;
					}
					if ($3 > 0)
					{
						int target = ($3 > INT_MAX - *countGroups) ? INT_MAX : *countGroups + $3;
						frAddGroup(&yyget_extra(scanner)->fwdRefs, target, @3.first_line, @3.first_column, @3.last_column);
					}
					if (!push_frame(yyget_extra(scanner), 0, 0))
					{ yyerror(&@3, scanner, pTree, szInput, countGroups, "out of memory.\n"); YYABORT; }
					val.iVal = $3;
					$$ = con(&yyget_extra(scanner)->arena, AST_COND_GROUP_REL, val);
				}
				| T_KW_GROUP T_INTEGER
				{
					Valore val;
					if ($2 <= 0)
					{
						yyerror(&@2, scanner, pTree, szInput, countGroups, "invalid group number.\n");
						YYABORT;
					}
					if ($2 > *countGroups)
						frAddGroup(&yyget_extra(scanner)->fwdRefs, $2, @2.first_line, @2.first_column, @2.last_column);
					if (!push_frame(yyget_extra(scanner), 0, 0))
					{ yyerror(&@2, scanner, pTree, szInput, countGroups, "out of memory.\n"); YYABORT; }
					val.iVal = $2;
					$$ = con(&yyget_extra(scanner)->arena, AST_COND_GROUP_NUM, val);
				}
				| T_KW_GROUP group_name
				{
					HashTable *pDati = NULL;
					HashTable **ht = yyget_extra(scanner)->pHT_NamedGroups;
					int rGroup = parse_cond_r_group($2);
					if ((!ht || htFind(ht, $2, &pDati) == -1) &&
						!(rGroup > 0 && rGroup <= *countGroups) &&
						!frAddNameOrGroup(&yyget_extra(scanner)->fwdRefs, $2, rGroup, @2.first_line, @2.first_column, @2.last_column))
					{
						yyerror(&@2, scanner, pTree, szInput, countGroups, "out of memory.\n");
						free($2);
						YYABORT;
					}
					if (!push_frame(yyget_extra(scanner), 0, 0))
					{ yyerror(&@2, scanner, pTree, szInput, countGroups, "out of memory.\n"); free($2); YYABORT; }
					$$ = conStr(&yyget_extra(scanner)->arena, AST_COND_GROUP_NAME, $2);
				}
				| T_KW_RECURSION
				{
					Valore val;
					if (!push_frame(yyget_extra(scanner), 0, 0))
					{ yyerror(&@1, scanner, pTree, szInput, countGroups, "out of memory.\n"); YYABORT; }
					val.iVal = 0;
					$$ = con(&yyget_extra(scanner)->arena, AST_COND_RECURSE, val);
				}
				| T_KW_GROUP T_KW_RECURSION group_name
				{
					HashTable *pDati = NULL;
					HashTable **ht = yyget_extra(scanner)->pHT_NamedGroups;
					if ((!ht || htFind(ht, $3, &pDati) == -1) &&
						!frAddName(&yyget_extra(scanner)->fwdRefs, $3, @3.first_line, @3.first_column, @3.last_column))
					{
						yyerror(&@3, scanner, pTree, szInput, countGroups, "out of memory.\n");
						free($3);
						YYABORT;
					}
					if (!push_frame(yyget_extra(scanner), 0, 0))
					{ yyerror(&@3, scanner, pTree, szInput, countGroups, "out of memory.\n"); free($3); YYABORT; }
					$$ = conStr(&yyget_extra(scanner)->arena, AST_COND_NAMED_RECURSE, $3);
				}
				| T_KW_DEFINE
				{
					Valore val;
					if (!push_frame(yyget_extra(scanner), 0, 0))
					{ yyerror(&@1, scanner, pTree, szInput, countGroups, "out of memory.\n"); YYABORT; }
					val.iVal = 0;
					$$ = con(&yyget_extra(scanner)->arena, AST_COND_DEFINE, val);
				}
				| lookaround
				{
					if (!push_frame(yyget_extra(scanner), 0, 0))
					{ yyerror(&@1, scanner, pTree, szInput, countGroups, "out of memory.\n"); YYABORT; }
					$$ = $1;
				}
				;

conditional:
				T_KW_IF T_KW_CONDITION T_LPAREN cond_head T_RPAREN T_KW_THEN T_LPAREN re T_RPAREN
				{
					pop_frame(yyget_extra(scanner), countGroups);
					$$ = opr(&yyget_extra(scanner)->arena, AST_CONDITIONAL, 2, $4, $8);
				}
				| T_KW_IF T_KW_CONDITION T_LPAREN cond_head T_RPAREN T_KW_THEN T_LPAREN re T_RPAREN T_KW_ELSE T_LPAREN re T_RPAREN
				{
					pop_frame(yyget_extra(scanner), countGroups);
					if ($4->type == typeCon && $4->type1 == AST_COND_DEFINE)
					{
						yyerror(&@10, scanner, pTree, szInput, countGroups, "DEFINE condition does not allow an 'else' branch.\n");
						YYABORT;
					}
					$$ = opr(&yyget_extra(scanner)->arena, AST_CONDITIONAL, 3, $4, $8, $12);
				}
				;

inline_flags:
				T_KW_FLAGS group_name
				{
					if (!is_valid_flags($2))
					{
						yyerror(&@2, scanner, pTree, szInput, countGroups, "invalid regex flags.\n");
						free($2);
						$$ = NULL;
						YYABORT;
					}
					apply_dupnames_flag(&yyget_extra(scanner)->dupNames, $2);
					$$ = conStr(&yyget_extra(scanner)->arena, AST_INLINE_FLAGS, $2);
				}
				;
anchor:
				T_KW_START T_KW_OF T_KW_THE T_KW_RETURNED T_KW_MATCH
				{
					MyLexParam *pParam = yyget_extra(scanner);
					Valore val;
					if (pParam->lookaroundDepth > 0)
					{
						yyerror(&@1, scanner, pTree, szInput, countGroups, "\\K is not allowed inside a lookaround.\n");
						$$ = NULL;
						YYABORT;
					}
					val.iVal = 0;
					$$ = con(&pParam->arena, AST_KAPPA, val);
				}
				| T_KW_START T_KW_OF T_KW_THE T_KW_LINE
				{
					Valore val;
					val.cVal = '^';
					$$ = con(&yyget_extra(scanner)->arena, AST_ANCHOR_BEGIN, val);
				}
				| T_KW_END T_KW_OF T_KW_THE T_KW_LINE
				{
					Valore val;
					val.cVal = '$';
					$$ = con(&yyget_extra(scanner)->arena, AST_ANCHOR_END, val);
				}
				| T_KW_ABSOLUTE T_KW_START T_KW_OF T_KW_THE T_KW_STRING
				{
					Valore val;
					val.cVal = 'A';
					$$ = con(&yyget_extra(scanner)->arena, AST_ANCHOR_STR_BEGIN, val);
				}
				| T_KW_ABSOLUTE T_KW_END T_KW_OF T_KW_THE T_KW_STRING
				{
					Valore val;
					val.cVal = 'z';
					$$ = con(&yyget_extra(scanner)->arena, AST_ANCHOR_STR_END, val);
				}
				| T_KW_END T_KW_OF T_KW_THE T_KW_STRING
				{
					Valore val;
					val.cVal = 'Z';
					$$ = con(&yyget_extra(scanner)->arena, AST_ANCHOR_STR_END_NL, val);
				}
				;

lookaround:		T_KW_IF T_KW_AND T_KW_ONLY T_KW_IF T_KW_FOLLOWED T_KW_BY T_LPAREN
				{
					if (!push_frame(yyget_extra(scanner), 0, 0))
					{ yyerror(&@7, scanner, pTree, szInput, countGroups, "out of memory.\n"); YYABORT; }
					yyget_extra(scanner)->lookaroundDepth++;
				}
				re T_RPAREN
				{
					yyget_extra(scanner)->lookaroundDepth--;
					pop_frame(yyget_extra(scanner), countGroups);
					$$ = opr(&yyget_extra(scanner)->arena, AST_POSITIVE_LOOKAHEAD, 1, $9);
				}
				| T_KW_IF T_KW_AND T_KW_ONLY T_KW_IF T_KW_NOT T_KW_FOLLOWED T_KW_BY T_LPAREN
				{
					if (!push_frame(yyget_extra(scanner), 0, 0))
					{ yyerror(&@8, scanner, pTree, szInput, countGroups, "out of memory.\n"); YYABORT; }
					yyget_extra(scanner)->lookaroundDepth++;
				}
				re T_RPAREN
				{
					yyget_extra(scanner)->lookaroundDepth--;
					pop_frame(yyget_extra(scanner), countGroups);
					$$ = opr(&yyget_extra(scanner)->arena, AST_NEGATIVE_LOOKAHEAD, 1, $10);
				}
				| T_KW_IF T_KW_AND T_KW_ONLY T_KW_IF T_KW_PRECEDED T_KW_BY T_LPAREN
				{
					if (!push_frame(yyget_extra(scanner), 0, 0))
					{ yyerror(&@7, scanner, pTree, szInput, countGroups, "out of memory.\n"); YYABORT; }
					yyget_extra(scanner)->lookaroundDepth++;
				}
				re T_RPAREN
				{
					yyget_extra(scanner)->lookaroundDepth--;
					pop_frame(yyget_extra(scanner), countGroups);
					$$ = opr(&yyget_extra(scanner)->arena, AST_POSITIVE_LOOKBEHIND, 1, $9);
				}
				| T_KW_IF T_KW_AND T_KW_ONLY T_KW_IF T_KW_NOT T_KW_PRECEDED T_KW_BY T_LPAREN
				{
					if (!push_frame(yyget_extra(scanner), 0, 0))
					{ yyerror(&@8, scanner, pTree, szInput, countGroups, "out of memory.\n"); YYABORT; }
					yyget_extra(scanner)->lookaroundDepth++;
				}
				re T_RPAREN
				{
					yyget_extra(scanner)->lookaroundDepth--;
					pop_frame(yyget_extra(scanner), countGroups);
					$$ = opr(&yyget_extra(scanner)->arena, AST_NEGATIVE_LOOKBEHIND, 1, $10);
				}
				;
star:
				T_KW_ZERO T_KW_OR T_KW_MORE elementary_re
				{ $$ = opr(&yyget_extra(scanner)->arena, AST_STAR, 1, $4); }
				| T_KW_ZERO T_KW_OR T_KW_MORE elementary_re T_KW_LAZY
				{ $$ = opr(&yyget_extra(scanner)->arena, AST_LAZY_STAR, 1, $4); }
				| T_KW_ZERO T_KW_OR T_KW_MORE elementary_re T_KW_POSSESSIVE
				{ $$ = opr(&yyget_extra(scanner)->arena, AST_POSSESSIVE_STAR, 1, $4); }
				;

plus:
				T_KW_ONE T_KW_OR T_KW_MORE elementary_re
				{ $$ = opr(&yyget_extra(scanner)->arena, AST_PLUS, 1, $4); }
				| T_KW_ONE T_KW_OR T_KW_MORE elementary_re T_KW_LAZY
				{ $$ = opr(&yyget_extra(scanner)->arena, AST_LAZY_PLUS, 1, $4); }
				| T_KW_ONE T_KW_OR T_KW_MORE elementary_re T_KW_POSSESSIVE
				{ $$ = opr(&yyget_extra(scanner)->arena, AST_POSSESSIVE_PLUS, 1, $4); }
				;

question:
				T_KW_ZERO T_KW_OR T_KW_ONE elementary_re
				{ $$ = opr(&yyget_extra(scanner)->arena, AST_QUESTION, 1, $4); }
				| T_KW_ZERO T_KW_OR T_KW_ONE elementary_re T_KW_LAZY
				{ $$ = opr(&yyget_extra(scanner)->arena, AST_LAZY_QUESTION, 1, $4); }
				| T_KW_ZERO T_KW_OR T_KW_ONE elementary_re T_KW_POSSESSIVE
				{ $$ = opr(&yyget_extra(scanner)->arena, AST_POSSESSIVE_QUESTION, 1, $4); }
				;

reprange:
				T_INTEGER T_KW_TO T_INTEGER T_KW_REPETITIONS T_KW_OF elementary_re
				{ $$ = make_reprange(scanner, pTree, szInput, countGroups, AST_REPRANGE, $1, &@1, $3, &@3, $6); if (!$$) YYABORT; }
				| T_INTEGER T_KW_TO T_INTEGER T_KW_REPETITIONS T_KW_OF elementary_re T_KW_LAZY
				{ $$ = make_reprange(scanner, pTree, szInput, countGroups, AST_LAZY_REPRANGE, $1, &@1, $3, &@3, $6); if (!$$) YYABORT; }
				| T_INTEGER T_KW_TO T_INTEGER T_KW_REPETITIONS T_KW_OF elementary_re T_KW_POSSESSIVE
				{ $$ = make_reprange(scanner, pTree, szInput, countGroups, AST_POSSESSIVE_REPRANGE, $1, &@1, $3, &@3, $6); if (!$$) YYABORT; }
				| T_INTEGER T_KW_REPETITIONS T_KW_OF elementary_re
				{ $$ = make_reprange(scanner, pTree, szInput, countGroups, AST_REPRANGE, $1, &@1, $1, &@1, $4); if (!$$) YYABORT; }
				| T_INTEGER T_KW_REPETITIONS T_KW_OF elementary_re T_KW_LAZY
				{ $$ = make_reprange(scanner, pTree, szInput, countGroups, AST_LAZY_REPRANGE, $1, &@1, $1, &@1, $4); if (!$$) YYABORT; }
				| T_INTEGER T_KW_REPETITIONS T_KW_OF elementary_re T_KW_POSSESSIVE
				{ $$ = make_reprange(scanner, pTree, szInput, countGroups, AST_POSSESSIVE_REPRANGE, $1, &@1, $1, &@1, $4); if (!$$) YYABORT; }
				| T_KW_AT T_KW_LEAST T_INTEGER T_KW_REPETITIONS T_KW_OF elementary_re
				{ $$ = make_reprange(scanner, pTree, szInput, countGroups, AST_REPRANGE, $3, &@3, -1, &@3, $6); if (!$$) YYABORT; }
				| T_KW_AT T_KW_LEAST T_INTEGER T_KW_REPETITIONS T_KW_OF elementary_re T_KW_LAZY
				{ $$ = make_reprange(scanner, pTree, szInput, countGroups, AST_LAZY_REPRANGE, $3, &@3, -1, &@3, $6); if (!$$) YYABORT; }
				| T_KW_AT T_KW_LEAST T_INTEGER T_KW_REPETITIONS T_KW_OF elementary_re T_KW_POSSESSIVE
				{ $$ = make_reprange(scanner, pTree, szInput, countGroups, AST_POSSESSIVE_REPRANGE, $3, &@3, -1, &@3, $6); if (!$$) YYABORT; }
				;
elementary_re:
				group { $$ = $1; }
				| lookaround { $$ = $1; }
				| string { $$ = $1; }
				| any { $$ = $1; }
				| unicode_any { $$ = $1; }
				| unicode_prop { $$ = $1; }
				| backref { $$ = $1; }
				| char { $$ = $1; }
				| nul { $$ = $1; }
				| octal { $$ = $1; }
				| hex { $$ = $1; }
				| unicode { $$ = $1; }
				| set { $$ = $1; }
				| conditional { $$ = $1; }
				| T_KW_RECURSION T_KW_ON T_KW_THE T_KW_ENTIRE T_KW_EXPRESSION
				{ Valore val; val.iVal = 0; $$ = con(&yyget_extra(scanner)->arena, AST_RECURSE, val); }
				| T_KW_A T_KW_NEWLINE T_KW_SEQUENCE
				{ Valore val; val.cVal = 'R'; $$ = con(&yyget_extra(scanner)->arena, AST_NEWLINE_SEQ, val); }
				| T_KW_A T_KW_CHARACTER T_KW_OTHER T_KW_THAN T_KW_NEWLINE
				{ Valore val; val.cVal = 'N'; $$ = con(&yyget_extra(scanner)->arena, AST_NON_NEWLINE, val); }
				| T_KW_A T_KW_SINGLE T_KW_CODE T_KW_UNIT
				{ Valore val; val.cVal = 'C'; $$ = con(&yyget_extra(scanner)->arena, AST_CODE_UNIT, val); }
				| T_KW_CALL T_KW_TO T_KW_GROUP T_INTEGER
				{
					Valore val;
					if ($4 > *countGroups)
						frAddGroup(&yyget_extra(scanner)->fwdRefs, $4, @4.first_line, @4.first_column, @4.last_column);
					val.iVal = $4;
					$$ = con(&yyget_extra(scanner)->arena, AST_RECURSE, val);
				}
				| T_KW_CALL T_KW_TO T_KW_RELATIVE T_KW_GROUP T_REL_INTEGER
				{
					Valore val;
					if ($5 == 0 || ($5 < 0 && -$5 > *countGroups))
					{
						yyerror(&@5, scanner, pTree, szInput, countGroups, "invalid relative group call.\n");
						YYABORT;
					}
					if ($5 > 0)
					{
						int target = ($5 > INT_MAX - *countGroups) ? INT_MAX : *countGroups + $5;
						frAddGroup(&yyget_extra(scanner)->fwdRefs, target, @5.first_line, @5.first_column, @5.last_column);
					}
					val.iVal = $5;
					$$ = con(&yyget_extra(scanner)->arena, AST_REL_RECURSE, val);
				}
				| T_KW_CALL T_KW_TO T_KW_GROUP group_name
				{
					HashTable *pDati = NULL;
					HashTable **ht = yyget_extra(scanner)->pHT_NamedGroups;
					if ((!ht || htFind(ht, $4, &pDati) == -1) &&
						!frAddName(&yyget_extra(scanner)->fwdRefs, $4, @4.first_line, @4.first_column, @4.last_column))
					{
						yyerror(&@4, scanner, pTree, szInput, countGroups, "out of memory.\n");
						free($4);
						YYABORT;
					}
					$$ = conStr(&yyget_extra(scanner)->arena, AST_NAMED_RECURSE, $4);
				}
				| T_KW_BACKTRACKING T_KW_CONTROL group_name
				{
					Valore val;
					val.strVal = build_backtrack_verb($3, NULL);
					if (!val.strVal)
					{
						yyerror(&@3, scanner, pTree, szInput, countGroups, "invalid backtracking control verb.\n");
						free($3);
						YYABORT;
					}
					free($3);
					$$ = conStr(&yyget_extra(scanner)->arena, AST_BACKTRACK_VERB, val.strVal);
				}
				| T_KW_BACKTRACKING T_KW_CONTROL group_name T_KW_WITH T_KW_NAME group_name
				{
					Valore val;
					val.strVal = build_backtrack_verb($3, $6);
					if (!val.strVal)
					{
						yyerror(&@3, scanner, pTree, szInput, countGroups, "invalid backtracking control verb.\n");
						free($3);
						free($6);
						YYABORT;
					}
					free($3);
					free($6);
					$$ = conStr(&yyget_extra(scanner)->arena, AST_BACKTRACK_VERB, val.strVal);
				}
				;
group:
				T_LPAREN
				{
					(*countGroups)++;
					if (!push_frame(yyget_extra(scanner), 0, 0))
					{ yyerror(&@1, scanner, pTree, szInput, countGroups, "out of memory.\n"); YYABORT; }
				}
				re T_RPAREN
				{
					pop_frame(yyget_extra(scanner), countGroups);
					$$ = opr(&yyget_extra(scanner)->arena, AST_GROUP, 1, $3);
				}
				| T_KW_NON_CAPTURING T_KW_GROUP T_LPAREN
				{
					if (!push_frame(yyget_extra(scanner), 0, 0))
					{ yyerror(&@3, scanner, pTree, szInput, countGroups, "out of memory.\n"); YYABORT; }
				}
				re T_RPAREN
				{
					pop_frame(yyget_extra(scanner), countGroups);
					$$ = opr(&yyget_extra(scanner)->arena, AST_NONCAP_GROUP, 1, $5);
				}
				| T_KW_GROUP group_name T_LPAREN
				{
					MyLexParam *pParam = yyget_extra(scanner);
					char szError[1024];
					(*countGroups)++;
					if (!register_named_group(pParam, $2, *countGroups, szError, sizeof(szError)))
					{
						yyerror(&@2, scanner, pTree, szInput, countGroups, szError);
						YYABORT;
					}
					if (!push_frame(pParam, 0, 0))
					{ yyerror(&@3, scanner, pTree, szInput, countGroups, "out of memory.\n"); YYABORT; }
				}
				re T_RPAREN
				{
					nodeType *pName;
					pop_frame(yyget_extra(scanner), countGroups);
					pName = conStr(&yyget_extra(scanner)->arena, AST_GROUP_NAME, $2);
					$$ = opr(&yyget_extra(scanner)->arena, AST_NAMED_GROUP, 2, pName, $5);
				}
				| T_KW_GROUP T_KW_WITH T_KW_FLAGS group_name T_LPAREN
				{
					MyLexParam *pParam = yyget_extra(scanner);
					if (!is_valid_flags($4))
					{
						yyerror(&@4, scanner, pTree, szInput, countGroups, "invalid regex flags.\n");
						YYABORT;
					}
					if (!push_frame(pParam, 0, 0))
					{ yyerror(&@5, scanner, pTree, szInput, countGroups, "out of memory.\n"); YYABORT; }
					apply_dupnames_flag(&pParam->dupNames, $4);
				}
				re T_RPAREN
				{
					nodeType *pFlags;
					pop_frame(yyget_extra(scanner), countGroups);
					pFlags = conStr(&yyget_extra(scanner)->arena, AST_INLINE_FLAGS, $4);
					$$ = opr(&yyget_extra(scanner)->arena, AST_FLAGS_GROUP, 2, pFlags, $7);
				}
				| T_KW_ATOMIC T_KW_GROUP T_LPAREN
				{
					if (!push_frame(yyget_extra(scanner), 0, 0))
					{ yyerror(&@3, scanner, pTree, szInput, countGroups, "out of memory.\n"); YYABORT; }
				}
				re T_RPAREN
				{
					pop_frame(yyget_extra(scanner), countGroups);
					$$ = opr(&yyget_extra(scanner)->arena, AST_ATOMIC_GROUP, 1, $5);
				}
				| T_KW_BRANCH T_KW_RESET T_KW_GROUP T_LPAREN
				{
					if (!push_frame(yyget_extra(scanner), 1, *countGroups))
					{ yyerror(&@4, scanner, pTree, szInput, countGroups, "out of memory.\n"); YYABORT; }
				}
				re T_RPAREN
				{
					pop_frame(yyget_extra(scanner), countGroups);
					$$ = opr(&yyget_extra(scanner)->arena, AST_BRANCH_RESET_GROUP, 1, $6);
				}
				;

group_name:
				T_STRING { $$ = $1; }
				| T_CHAR { $$ = (char *)malloc(strlen($1) + 1); strcpy($$, $1); }
				;

string:			T_STRING { $$ = conStr(&yyget_extra(scanner)->arena, AST_STRING, $1); } ;

any:			T_KW_ANY T_KW_CHARACTER T_KW_EXCEPT T_KW_NEWLINE
				{ Valore val; val.cVal = '.'; $$ = con(&yyget_extra(scanner)->arena, AST_ANY, val); } ;

unicode_any:	T_KW_ANY T_KW_UNICODE T_KW_CHARACTER
				{ Valore val; val.cVal = '.'; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_ANY, val); } ;
unicode_prop:
				T_KW_A T_KW_UNICODE T_KW_CHARACTER T_COLON T_KW_ANY T_KW_KIND T_KW_OF T_KW_LETTER T_KW_FROM T_KW_ANY T_KW_LANGUAGE
				{ Valore val; val.iVal = UPROP_Letter; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_KW_OTHER T_KW_THAN T_KW_ANY T_KW_KIND T_KW_OF T_KW_LETTER T_KW_FROM T_KW_ANY T_KW_LANGUAGE
				{ Valore val; val.iVal = -UPROP_Letter; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_COLON T_KW_A T_KW_LOWERCASE T_KW_LETTER T_KW_THAT T_KW_HAS T_KW_AN T_KW_UPPERCASE T_KW_VARIANT
				{ Valore val; val.iVal = UPROP_Lowercase_Letter; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_KW_OTHER T_KW_THAN T_KW_A T_KW_LOWERCASE T_KW_LETTER T_KW_THAT T_KW_HAS T_KW_AN T_KW_UPPERCASE T_KW_VARIANT
				{ Valore val; val.iVal = -UPROP_Lowercase_Letter; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_COLON T_KW_AN T_KW_UPPERCASE T_KW_LETTER T_KW_THAT T_KW_HAS T_KW_A T_KW_LOWERCASE T_KW_VARIANT
				{ Valore val; val.iVal = UPROP_Uppercase_Letter; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_KW_OTHER T_KW_THAN T_KW_AN T_KW_UPPERCASE T_KW_LETTER T_KW_THAT T_KW_HAS T_KW_A T_KW_LOWERCASE T_KW_VARIANT
				{ Valore val; val.iVal = -UPROP_Uppercase_Letter; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_COLON T_KW_A T_KW_TITLECASE T_KW_LETTER
				{ Valore val; val.iVal = UPROP_Titlecase_Letter; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_KW_OTHER T_KW_THAN T_KW_A T_KW_TITLECASE T_KW_LETTER
				{ Valore val; val.iVal = -UPROP_Titlecase_Letter; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_COLON T_KW_A T_KW_LETTER T_KW_THAT T_KW_EXISTS T_KW_IN T_KW_BOTH T_KW_LOWERCASE T_KW_AND T_KW_UPPERCASE T_KW_VARIANTS
				{ Valore val; val.iVal = UPROP_Cased_Letter; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_KW_OTHER T_KW_THAN T_KW_A T_KW_LETTER T_KW_THAT T_KW_EXISTS T_KW_IN T_KW_BOTH T_KW_LOWERCASE T_KW_AND T_KW_UPPERCASE T_KW_VARIANTS
				{ Valore val; val.iVal = -UPROP_Cased_Letter; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_COLON T_KW_A T_KW_SPECIAL T_KW_CHARACTER T_KW_USED T_KW_AS T_KW_A T_KW_LETTER
				{ Valore val; val.iVal = UPROP_Modifier_Letter; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_KW_OTHER T_KW_THAN T_KW_A T_KW_SPECIAL T_KW_CHARACTER T_KW_USED T_KW_AS T_KW_A T_KW_LETTER
				{ Valore val; val.iVal = -UPROP_Modifier_Letter; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_COLON T_KW_A T_KW_LETTER T_KW_OR T_KW_IDEOGRAPH T_KW_THAT T_KW_HAS T_KW_NO T_KW_LOWERCASE T_DIV T_KW_UPPERCASE T_KW_VARIANTS
				{ Valore val; val.iVal = UPROP_Other_Letter; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_KW_OTHER T_KW_THAN T_KW_A T_KW_LETTER T_KW_OR T_KW_IDEOGRAPH T_KW_THAT T_KW_HAS T_KW_NO T_KW_LOWERCASE T_DIV T_KW_UPPERCASE T_KW_VARIANTS
				{ Valore val; val.iVal = -UPROP_Other_Letter; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_COLON T_KW_A T_KW_CHARACTER T_KW_INTENDED T_KW_TO T_KW_BE T_KW_COMBINED T_KW_WITH T_KW_ANOTHER
				{ Valore val; val.iVal = UPROP_Mark; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_KW_OTHER T_KW_THAN T_KW_A T_KW_CHARACTER T_KW_INTENDED T_KW_TO T_KW_BE T_KW_COMBINED T_KW_WITH T_KW_ANOTHER
				{ Valore val; val.iVal = -UPROP_Mark; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_COLON T_KW_A T_KW_CHARACTER T_KW_INTENDED T_KW_TO T_KW_BE T_KW_COMBINED T_KW_WITH T_KW_ANOTHER T_KW_WITHOUT T_KW_TAKING T_KW_EXTRA T_KW_SPACE
				{ Valore val; val.iVal = UPROP_Non_Spacing_Mark; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_KW_OTHER T_KW_THAN T_KW_A T_KW_CHARACTER T_KW_INTENDED T_KW_TO T_KW_BE T_KW_COMBINED T_KW_WITH T_KW_ANOTHER T_KW_WITHOUT T_KW_TAKING T_KW_EXTRA T_KW_SPACE
				{ Valore val; val.iVal = -UPROP_Non_Spacing_Mark; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_COLON T_KW_A T_KW_CHARACTER T_KW_INTENDED T_KW_TO T_KW_BE T_KW_COMBINED T_KW_WITH T_KW_ANOTHER T_KW_THAT T_KW_TAKES T_KW_EXTRA T_KW_SPACE
				{ Valore val; val.iVal = UPROP_Spacing_Combining_Mark; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_KW_OTHER T_KW_THAN T_KW_A T_KW_CHARACTER T_KW_INTENDED T_KW_TO T_KW_BE T_KW_COMBINED T_KW_WITH T_KW_ANOTHER T_KW_THAT T_KW_TAKES T_KW_EXTRA T_KW_SPACE
				{ Valore val; val.iVal = -UPROP_Spacing_Combining_Mark; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_COLON T_KW_A T_KW_CHARACTER T_KW_THAT T_KW_ENCLOSES T_KW_THE T_KW_CHARACTER T_KW_IT T_KW_COMBINES T_KW_WITH
				{ Valore val; val.iVal = UPROP_Enclosing_Mark; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_KW_OTHER T_KW_THAN T_KW_A T_KW_CHARACTER T_KW_THAT T_KW_ENCLOSES T_KW_THE T_KW_CHARACTER T_KW_IT T_KW_COMBINES T_KW_WITH
				{ Valore val; val.iVal = -UPROP_Enclosing_Mark; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_COLON T_KW_ANY T_KW_KIND T_KW_OF T_KW_WHITESPACE T_KW_OR T_KW_INVISIBLE T_KW_SEPARATOR
				{ Valore val; val.iVal = UPROP_Separator; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_KW_OTHER T_KW_THAN T_KW_ANY T_KW_KIND T_KW_OF T_KW_WHITESPACE T_KW_OR T_KW_INVISIBLE T_KW_SEPARATOR
				{ Valore val; val.iVal = -UPROP_Separator; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_COLON T_KW_AN T_KW_INVISIBLE T_KW_SEPARATOR T_KW_CHARACTER T_KW_THAT T_KW_TAKES T_KW_UP T_KW_SPACE
				{ Valore val; val.iVal = UPROP_Space_Separator; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_KW_OTHER T_KW_THAN T_KW_AN T_KW_INVISIBLE T_KW_SEPARATOR T_KW_CHARACTER T_KW_THAT T_KW_TAKES T_KW_UP T_KW_SPACE
				{ Valore val; val.iVal = -UPROP_Space_Separator; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_COLON T_KW_A T_KW_LINE T_KW_SEPARATOR
				{ Valore val; val.iVal = UPROP_Line_Separator; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_KW_OTHER T_KW_THAN T_KW_A T_KW_LINE T_KW_SEPARATOR
				{ Valore val; val.iVal = -UPROP_Line_Separator; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_COLON T_KW_A T_KW_PARAGRAPH T_KW_SEPARATOR
				{ Valore val; val.iVal = UPROP_Paragraph_Separator; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_KW_OTHER T_KW_THAN T_KW_A T_KW_PARAGRAPH T_KW_SEPARATOR
				{ Valore val; val.iVal = -UPROP_Paragraph_Separator; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_COLON T_KW_ANY T_KW_SYMBOL
				{ Valore val; val.iVal = UPROP_Symbol; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_KW_OTHER T_KW_THAN T_KW_ANY T_KW_SYMBOL
				{ Valore val; val.iVal = -UPROP_Symbol; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_COLON T_KW_ANY T_KW_MATH T_KW_SYMBOL
				{ Valore val; val.iVal = UPROP_Math_Symbol; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_KW_OTHER T_KW_THAN T_KW_ANY T_KW_MATH T_KW_SYMBOL
				{ Valore val; val.iVal = -UPROP_Math_Symbol; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_COLON T_KW_ANY T_KW_CURRENCY T_KW_SYMBOL
				{ Valore val; val.iVal = UPROP_Currency_Symbol; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_KW_OTHER T_KW_THAN T_KW_ANY T_KW_CURRENCY T_KW_SYMBOL
				{ Valore val; val.iVal = -UPROP_Currency_Symbol; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_COLON T_KW_A T_KW_MODIFIER T_KW_SYMBOL
				{ Valore val; val.iVal = UPROP_Modifier_Symbol; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_KW_OTHER T_KW_THAN T_KW_A T_KW_MODIFIER T_KW_SYMBOL
				{ Valore val; val.iVal = -UPROP_Modifier_Symbol; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_COLON T_KW_OTHER T_KW_SYMBOLS T_KW_THAT T_KW_ARE T_KW_NOT T_KW_MATH T_COMMA T_KW_CURRENCY T_COMMA T_KW_OR T_KW_MODIFIER T_KW_SYMBOLS
				{ Valore val; val.iVal = UPROP_Other_Symbol; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_KW_OTHER T_KW_THAN T_KW_OTHER T_KW_SYMBOLS T_KW_THAT T_KW_ARE T_KW_NOT T_KW_MATH T_COMMA T_KW_CURRENCY T_COMMA T_KW_OR T_KW_MODIFIER T_KW_SYMBOLS
				{ Valore val; val.iVal = -UPROP_Other_Symbol; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_COLON T_KW_ANY T_KW_KIND T_KW_OF T_KW_NUMERIC T_KW_CHARACTER T_KW_IN T_KW_ANY T_KW_SCRIPT
				{ Valore val; val.iVal = UPROP_Number; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_KW_OTHER T_KW_THAN T_KW_ANY T_KW_KIND T_KW_OF T_KW_NUMERIC T_KW_CHARACTER T_KW_IN T_KW_ANY T_KW_SCRIPT
				{ Valore val; val.iVal = -UPROP_Number; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_COLON T_KW_A T_KW_DIGIT T_KW_FROM T_KW_ZERO T_KW_TO T_KW_NINE T_KW_IN T_KW_ANY T_KW_SCRIPT T_KW_EXCEPT T_KW_IDEOGRAPHIC T_KW_SCRIPTS
				{ Valore val; val.iVal = UPROP_Decimal_Digit_Number; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_KW_OTHER T_KW_THAN T_KW_A T_KW_DIGIT T_KW_FROM T_KW_ZERO T_KW_TO T_KW_NINE T_KW_IN T_KW_ANY T_KW_SCRIPT T_KW_EXCEPT T_KW_IDEOGRAPHIC T_KW_SCRIPTS
				{ Valore val; val.iVal = -UPROP_Decimal_Digit_Number; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_COLON T_KW_A T_KW_LETTER_LIKE T_KW_NUMBER
				{ Valore val; val.iVal = UPROP_Letter_Number; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_KW_OTHER T_KW_THAN T_KW_A T_KW_LETTER_LIKE T_KW_NUMBER
				{ Valore val; val.iVal = -UPROP_Letter_Number; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_COLON T_KW_A T_KW_SUPERSCRIPT T_KW_OR T_KW_SUBSCRIPT T_KW_DIGIT T_KW_OR T_KW_A T_KW_NUMBER T_KW_OTHER T_KW_THAN T_KW_A T_KW_DIGIT T_KW_FROM T_KW_ZERO T_KW_TO T_KW_NINE
				{ Valore val; val.iVal = UPROP_Other_Number; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_KW_OTHER T_KW_THAN T_KW_A T_KW_SUPERSCRIPT T_KW_OR T_KW_SUBSCRIPT T_KW_DIGIT T_KW_OR T_KW_A T_KW_NUMBER T_KW_OTHER T_KW_THAN T_KW_A T_KW_DIGIT T_KW_FROM T_KW_ZERO T_KW_TO T_KW_NINE
				{ Valore val; val.iVal = -UPROP_Other_Number; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_COLON T_KW_ANY T_KW_PUNCTUATION T_KW_CHARACTER
				{ Valore val; val.iVal = UPROP_Punctuation; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_KW_OTHER T_KW_THAN T_KW_ANY T_KW_PUNCTUATION T_KW_CHARACTER
				{ Valore val; val.iVal = -UPROP_Punctuation; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_COLON T_KW_ANY T_KW_KIND T_KW_OF T_KW_DASH T_KW_OR T_KW_HYPHEN
				{ Valore val; val.iVal = UPROP_Dash_Punctuation; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_KW_OTHER T_KW_THAN T_KW_ANY T_KW_KIND T_KW_OF T_KW_DASH T_KW_OR T_KW_HYPHEN
				{ Valore val; val.iVal = -UPROP_Dash_Punctuation; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_COLON T_KW_ANY T_KW_KIND T_KW_OF T_KW_OPENING T_KW_BRACKET
				{ Valore val; val.iVal = UPROP_Open_Punctuation; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_KW_OTHER T_KW_THAN T_KW_ANY T_KW_KIND T_KW_OF T_KW_OPENING T_KW_BRACKET
				{ Valore val; val.iVal = -UPROP_Open_Punctuation; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_COLON T_KW_ANY T_KW_KIND T_KW_OF T_KW_CLOSING T_KW_BRACKET
				{ Valore val; val.iVal = UPROP_Close_Punctuation; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_KW_OTHER T_KW_THAN T_KW_ANY T_KW_KIND T_KW_OF T_KW_CLOSING T_KW_BRACKET
				{ Valore val; val.iVal = -UPROP_Close_Punctuation; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_COLON T_KW_ANY T_KW_KIND T_KW_OF T_KW_OPENING T_KW_QUOTE
				{ Valore val; val.iVal = UPROP_Initial_Punctuation; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_KW_OTHER T_KW_THAN T_KW_ANY T_KW_KIND T_KW_OF T_KW_OPENING T_KW_QUOTE
				{ Valore val; val.iVal = -UPROP_Initial_Punctuation; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_COLON T_KW_ANY T_KW_KIND T_KW_OF T_KW_CLOSING T_KW_QUOTE
				{ Valore val; val.iVal = UPROP_Final_Punctuation; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_KW_OTHER T_KW_THAN T_KW_ANY T_KW_KIND T_KW_OF T_KW_CLOSING T_KW_QUOTE
				{ Valore val; val.iVal = -UPROP_Final_Punctuation; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_COLON T_KW_A T_KW_CONNECTOR T_KW_CHARACTER
				{ Valore val; val.iVal = UPROP_Connector_Punctuation; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_KW_OTHER T_KW_THAN T_KW_A T_KW_CONNECTOR T_KW_CHARACTER
				{ Valore val; val.iVal = -UPROP_Connector_Punctuation; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_COLON T_KW_ANY T_KW_KIND T_KW_OF T_KW_PUNCTUATION T_KW_CHARACTER T_KW_OTHER T_KW_THAN T_KW_A T_KW_DASH T_COMMA T_KW_BRACKET T_COMMA T_KW_QUOTE T_COMMA T_KW_OR T_KW_CONNECTOR
				{ Valore val; val.iVal = UPROP_Other_Punctuation; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_KW_OTHER T_KW_THAN T_KW_ANY T_KW_KIND T_KW_OF T_KW_PUNCTUATION T_KW_CHARACTER T_KW_OTHER T_KW_THAN T_KW_A T_KW_DASH T_COMMA T_KW_BRACKET T_COMMA T_KW_QUOTE T_COMMA T_KW_OR T_KW_CONNECTOR
				{ Valore val; val.iVal = -UPROP_Other_Punctuation; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_COLON T_KW_INVISIBLE T_KW_CONTROL T_KW_CHARACTERS T_KW_AND T_KW_UNUSED T_KW_CODE T_KW_POINTS
				{ Valore val; val.iVal = UPROP_Other; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_KW_OTHER T_KW_THAN T_KW_INVISIBLE T_KW_CONTROL T_KW_CHARACTERS T_KW_AND T_KW_UNUSED T_KW_CODE T_KW_POINTS
				{ Valore val; val.iVal = -UPROP_Other; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_COLON T_KW_AN T_KW_ASCII T_KW_OR T_KW_LATIN1 T_KW_CONTROL T_KW_CHARACTER
				{ Valore val; val.iVal = UPROP_Control; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_KW_OTHER T_KW_THAN T_KW_AN T_KW_ASCII T_KW_OR T_KW_LATIN1 T_KW_CONTROL T_KW_CHARACTER
				{ Valore val; val.iVal = -UPROP_Control; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_COLON T_KW_AN T_KW_INVISIBLE T_KW_FORMATTING T_KW_INDICATOR
				{ Valore val; val.iVal = UPROP_Format; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_KW_OTHER T_KW_THAN T_KW_AN T_KW_INVISIBLE T_KW_FORMATTING T_KW_INDICATOR
				{ Valore val; val.iVal = -UPROP_Format; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_COLON T_KW_RESERVED T_KW_FOR T_KW_PRIVATE T_KW_USE
				{ Valore val; val.iVal = UPROP_Private_Use; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_KW_OTHER T_KW_THAN T_KW_RESERVED T_KW_FOR T_KW_PRIVATE T_KW_USE
				{ Valore val; val.iVal = -UPROP_Private_Use; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_COLON T_KW_SURROGATES T_KW_IN T_KW_UTF16 T_KW_ENCODING
				{ Valore val; val.iVal = UPROP_Surrogate; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_KW_OTHER T_KW_THAN T_KW_SURROGATES T_KW_IN T_KW_UTF16 T_KW_ENCODING
				{ Valore val; val.iVal = -UPROP_Surrogate; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_COLON T_KW_ANY T_KW_CODE T_KW_POINT T_KW_TO T_KW_WHICH T_KW_NO T_KW_CHARACTER T_KW_HAS T_KW_BEEN T_KW_ASSIGNED
				{ Valore val; val.iVal = UPROP_Unassigned; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_KW_OTHER T_KW_THAN T_KW_ANY T_KW_CODE T_KW_POINT T_KW_TO T_KW_WHICH T_KW_NO T_KW_CHARACTER T_KW_HAS T_KW_BEEN T_KW_ASSIGNED
				{ Valore val; val.iVal = -UPROP_Unassigned; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_COLON T_KW_ANY T_KW_UNICODE T_KW_CHARACTER
				{ Valore val; val.iVal = UPROP_Any; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_KW_OTHER T_KW_THAN T_KW_ANY T_KW_UNICODE T_KW_CHARACTER
				{ Valore val; val.iVal = -UPROP_Any; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_COLON T_KW_ANY T_KW_ALPHANUMERIC T_KW_UNICODE T_KW_CHARACTER
				{ Valore val; val.iVal = UPROP_Xan; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_KW_OTHER T_KW_THAN T_KW_ANY T_KW_ALPHANUMERIC T_KW_UNICODE T_KW_CHARACTER
				{ Valore val; val.iVal = -UPROP_Xan; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_COLON T_KW_ANY T_KW_POSIX T_KW_UNICODE T_KW_WHITESPACE
				{ Valore val; val.iVal = UPROP_Xps; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_KW_OTHER T_KW_THAN T_KW_ANY T_KW_POSIX T_KW_UNICODE T_KW_WHITESPACE
				{ Valore val; val.iVal = -UPROP_Xps; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_COLON T_KW_ANY T_KW_PERL T_KW_UNICODE T_KW_WHITESPACE
				{ Valore val; val.iVal = UPROP_Xsp; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_KW_OTHER T_KW_THAN T_KW_ANY T_KW_PERL T_KW_UNICODE T_KW_WHITESPACE
				{ Valore val; val.iVal = -UPROP_Xsp; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_COLON T_KW_ANY T_KW_CHARACTER T_KW_REPRESENTABLE T_KW_WITH T_KW_UNIVERSAL T_KW_CHARACTER T_KW_NAME
				{ Valore val; val.iVal = UPROP_Xuc; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_KW_OTHER T_KW_THAN T_KW_ANY T_KW_CHARACTER T_KW_REPRESENTABLE T_KW_WITH T_KW_UNIVERSAL T_KW_CHARACTER T_KW_NAME
				{ Valore val; val.iVal = -UPROP_Xuc; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_COLON T_KW_ANY T_KW_PERL T_KW_UNICODE T_KW_WORD T_KW_CHARACTER
				{ Valore val; val.iVal = UPROP_Xwd; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_KW_OTHER T_KW_THAN T_KW_ANY T_KW_PERL T_KW_UNICODE T_KW_WORD T_KW_CHARACTER
				{ Valore val; val.iVal = -UPROP_Xwd; $$ = con(&yyget_extra(scanner)->arena, AST_UNICODE_PROP, val); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_KW_BELONGING T_KW_TO T_KW_SCRIPT T_UNICODE_SCRIPT
				{ $$ = conStr(&yyget_extra(scanner)->arena, AST_UNICODE_SCRIPT, $7); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_KW_NOT T_KW_BELONGING T_KW_TO T_KW_SCRIPT T_UNICODE_SCRIPT
				{ $$ = conStr(&yyget_extra(scanner)->arena, AST_UNICODE_SCRIPT_NEG, $8); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_KW_IN T_KW_BLOCK T_UNICODE_BLOCK
				{ $$ = conStr(&yyget_extra(scanner)->arena, AST_UNICODE_BLOCK, $6); }
				| T_KW_A T_KW_UNICODE T_KW_CHARACTER T_KW_NOT T_KW_IN T_KW_BLOCK T_UNICODE_BLOCK
				{ $$ = conStr(&yyget_extra(scanner)->arena, AST_UNICODE_BLOCK_NEG, $7); }
				;
backref:
				T_KW_GROUP T_INTEGER
				{
					Valore val;
					val.iVal = $2;
					if ($2 > *countGroups)
						frAddGroup(&yyget_extra(scanner)->fwdRefs, $2, @2.first_line, @2.first_column, @2.last_column);
					$$ = con(&yyget_extra(scanner)->arena, ($2 >= 10 && $2 > *countGroups) ? AST_FWD_BACKREF : AST_BACKREF, val);
				}
				| T_KW_RELATIVE T_KW_GROUP T_REL_INTEGER
				{
					Valore val;
					val.iVal = $3;
					if ($3 == 0 || ($3 < 0 && -$3 > *countGroups))
					{
						yyerror(&@3, scanner, pTree, szInput, countGroups, "backreference: invalid relative reference.\n");
						$$ = NULL;
						YYABORT;
					}
					if ($3 > 0)
					{
						int target = ($3 > INT_MAX - *countGroups) ? INT_MAX : *countGroups + $3;
						frAddGroup(&yyget_extra(scanner)->fwdRefs, target, @3.first_line, @3.first_column, @3.last_column);
					}
					$$ = con(&yyget_extra(scanner)->arena, AST_REL_BACKREF, val);
				}
				| T_KW_BACKREFERENCE T_KW_TO T_KW_GROUP group_name
				{
					HashTable *pDati = NULL;
					HashTable **ht = yyget_extra(scanner)->pHT_NamedGroups;
					if ((!ht || htFind(ht, $4, &pDati) == -1) &&
						!frAddName(&yyget_extra(scanner)->fwdRefs, $4, @4.first_line, @4.first_column, @4.last_column))
					{
						yyerror(&@4, scanner, pTree, szInput, countGroups, "out of memory.\n");
						free($4);
						YYABORT;
					}
					$$ = conStr(&yyget_extra(scanner)->arena, AST_NAMED_BACKREF, $4);
				}
				;

char:
				T_CHAR { Valore val; memcpy(val.utf8Val, $1, sizeof(val.utf8Val)); $$ = con(&yyget_extra(scanner)->arena, AST_CHAR, val); }
				| T_KW_A T_KW_TAB T_KW_CHARACTER { Valore val; val.cVal = 't'; $$ = con(&yyget_extra(scanner)->arena, AST_SPECIALCHAR, val); }
				| T_KW_A T_KW_VERTICAL T_KW_TAB T_KW_CHARACTER { Valore val; val.cVal = 'v'; $$ = con(&yyget_extra(scanner)->arena, AST_SPECIALCHAR, val); }
				| T_KW_A T_KW_CARRIAGE T_KW_RETURN T_KW_CHARACTER { Valore val; val.cVal = 'r'; $$ = con(&yyget_extra(scanner)->arena, AST_SPECIALCHAR, val); }
				| T_KW_A T_KW_NEWLINE T_KW_CHARACTER { Valore val; val.cVal = 'n'; $$ = con(&yyget_extra(scanner)->arena, AST_SPECIALCHAR, val); }
				| T_KW_AN T_KW_ALERT T_KW_CHARACTER { Valore val; val.cVal = 'a'; $$ = con(&yyget_extra(scanner)->arena, AST_SPECIALCHAR, val); }
				| T_KW_A T_KW_FORM T_KW_FEED T_KW_CHARACTER { Valore val; val.cVal = 'f'; $$ = con(&yyget_extra(scanner)->arena, AST_SPECIALCHAR, val); }
				| T_KW_AN T_KW_ESCAPE T_KW_CHARACTER { Valore val; val.cVal = 'e'; $$ = con(&yyget_extra(scanner)->arena, AST_SPECIALCHAR, val); }
				| T_KW_A T_KW_BACKSPACE T_KW_CHARACTER { Valore val; val.cVal = 'b'; $$ = con(&yyget_extra(scanner)->arena, AST_SPECIALCHAR, val); }
				| T_KW_A T_KW_NUMERIC T_KW_CHARACTER { Valore val; val.cVal = 'd'; $$ = con(&yyget_extra(scanner)->arena, AST_SPECIALCHAR, val); }
				| T_KW_A T_KW_NON_NUMERIC T_KW_CHARACTER { Valore val; val.cVal = 'D'; $$ = con(&yyget_extra(scanner)->arena, AST_SPECIALCHAR, val); }
				| T_KW_ANY T_KW_WHITESPACE { Valore val; val.cVal = 's'; $$ = con(&yyget_extra(scanner)->arena, AST_SPECIALCHAR, val); }
				| T_KW_ANY T_KW_CHARACTER T_KW_EXCEPT T_KW_WHITESPACE { Valore val; val.cVal = 'S'; $$ = con(&yyget_extra(scanner)->arena, AST_SPECIALCHAR, val); }
				| T_KW_AN T_KW_ALPHANUMERIC T_KW_OR T_KW_UNDERSCORE T_KW_CHARACTER { Valore val; val.cVal = 'w'; $$ = con(&yyget_extra(scanner)->arena, AST_SPECIALCHAR, val); }
				| T_KW_A T_KW_CHARACTER T_KW_THAT T_KW_IS T_KW_NEITHER T_KW_ALPHANUMERIC T_KW_NOR T_KW_UNDERSCORE { Valore val; val.cVal = 'W'; $$ = con(&yyget_extra(scanner)->arena, AST_SPECIALCHAR, val); }
				| T_KW_A T_KW_WORD T_KW_START { Valore val; val.cVal = '<'; $$ = con(&yyget_extra(scanner)->arena, AST_SPECIALCHAR, val); }
				| T_KW_A T_KW_WORD T_KW_END { Valore val; val.cVal = '>'; $$ = con(&yyget_extra(scanner)->arena, AST_SPECIALCHAR, val); }
				| T_KW_A T_KW_WORD T_KW_BOUNDARY { Valore val; val.cVal = 'b'; $$ = con(&yyget_extra(scanner)->arena, AST_SPECIALCHAR, val); }
				| T_KW_A T_KW_POSITION T_KW_THAT T_KW_IS T_KW_NOT T_KW_A T_KW_WORD T_KW_BOUNDARY { Valore val; val.cVal = 'B'; $$ = con(&yyget_extra(scanner)->arena, AST_SPECIALCHAR, val); }
				| T_KW_A T_KW_HORIZONTAL T_KW_WHITESPACE { Valore val; val.cVal = 'h'; $$ = con(&yyget_extra(scanner)->arena, AST_SPECIALCHAR, val); }
				| T_KW_A T_KW_CHARACTER T_KW_OTHER T_KW_THAN T_KW_HORIZONTAL T_KW_WHITESPACE { Valore val; val.cVal = 'H'; $$ = con(&yyget_extra(scanner)->arena, AST_SPECIALCHAR, val); }
				| T_KW_A T_KW_CHARACTER T_KW_OTHER T_KW_THAN T_KW_VERTICAL T_KW_WHITESPACE { Valore val; val.cVal = 'V'; $$ = con(&yyget_extra(scanner)->arena, AST_SPECIALCHAR, val); }
				| T_KW_AN T_KW_ASCII T_KW_CONTROL T_KW_CHARACTER T_CHAR { Valore val; val.cVal = $5[0]; $$ = con(&yyget_extra(scanner)->arena, AST_CONTROL_CHAR, val); }
				;
posix_char:
				T_KW_AN T_KW_ALPHANUMERIC T_KW_CHARACTER { Valore val; val.cVal = '.'; $$ = con(&yyget_extra(scanner)->arena, AST_POSIX_ALNUM, val); }
				| T_KW_A T_KW_NON_ALPHANUMERIC T_KW_CHARACTER { Valore val; val.cVal = '^'; $$ = con(&yyget_extra(scanner)->arena, AST_POSIX_ALNUM, val); }
				| T_KW_AN T_KW_ALPHABETIC T_KW_CHARACTER { Valore val; val.cVal = '.'; $$ = con(&yyget_extra(scanner)->arena, AST_POSIX_ALPHA, val); }
				| T_KW_A T_KW_NON_ALPHABETIC T_KW_CHARACTER { Valore val; val.cVal = '^'; $$ = con(&yyget_extra(scanner)->arena, AST_POSIX_ALPHA, val); }
				| T_KW_AN T_KW_ASCII T_KW_CHARACTER { Valore val; val.cVal = '.'; $$ = con(&yyget_extra(scanner)->arena, AST_POSIX_ASCII, val); }
				| T_KW_A T_KW_NON_ASCII T_KW_CHARACTER { Valore val; val.cVal = '^'; $$ = con(&yyget_extra(scanner)->arena, AST_POSIX_ASCII, val); }
				| T_KW_A T_KW_SPACE T_KW_OR T_KW_TAB T_KW_CHARACTER { Valore val; val.cVal = '.'; $$ = con(&yyget_extra(scanner)->arena, AST_POSIX_BLANK, val); }
				| T_KW_A T_KW_CHARACTER T_KW_OTHER T_KW_THAN T_KW_SPACE T_KW_AND T_KW_TAB { Valore val; val.cVal = '^'; $$ = con(&yyget_extra(scanner)->arena, AST_POSIX_BLANK, val); }
				| T_KW_A T_KW_CONTROL T_KW_CHARACTER { Valore val; val.cVal = '.'; $$ = con(&yyget_extra(scanner)->arena, AST_POSIX_CNTRL, val); }
				| T_KW_A T_KW_NON_CONTROL T_KW_CHARACTER { Valore val; val.cVal = '^'; $$ = con(&yyget_extra(scanner)->arena, AST_POSIX_CNTRL, val); }
				| T_KW_A T_KW_POSIX T_KW_NUMERIC T_KW_CHARACTER { Valore val; val.cVal = '.'; $$ = con(&yyget_extra(scanner)->arena, AST_POSIX_DIGIT, val); }
				| T_KW_A T_KW_POSIX T_KW_NON_NUMERIC T_KW_CHARACTER { Valore val; val.cVal = '^'; $$ = con(&yyget_extra(scanner)->arena, AST_POSIX_DIGIT, val); }
				| T_KW_A T_KW_VISIBLE T_KW_CHARACTER { Valore val; val.cVal = '.'; $$ = con(&yyget_extra(scanner)->arena, AST_POSIX_GRAPH, val); }
				| T_KW_A T_KW_NON_VISIBLE T_KW_CHARACTER { Valore val; val.cVal = '^'; $$ = con(&yyget_extra(scanner)->arena, AST_POSIX_GRAPH, val); }
				| T_KW_A T_KW_LOWERCASE T_KW_LETTER { Valore val; val.cVal = '.'; $$ = con(&yyget_extra(scanner)->arena, AST_POSIX_LOWER, val); }
				| T_KW_A T_KW_NON_LOWERCASE T_KW_LETTER { Valore val; val.cVal = '^'; $$ = con(&yyget_extra(scanner)->arena, AST_POSIX_LOWER, val); }
				| T_KW_A T_KW_PRINTABLE T_KW_CHARACTER { Valore val; val.cVal = '.'; $$ = con(&yyget_extra(scanner)->arena, AST_POSIX_PRINT, val); }
				| T_KW_A T_KW_NON_PRINTABLE T_KW_CHARACTER { Valore val; val.cVal = '^'; $$ = con(&yyget_extra(scanner)->arena, AST_POSIX_PRINT, val); }
				| T_KW_A T_KW_PUNCTUATION T_KW_CHARACTER { Valore val; val.cVal = '.'; $$ = con(&yyget_extra(scanner)->arena, AST_POSIX_PUNCT, val); }
				| T_KW_A T_KW_NON_PUNCTUATION T_KW_CHARACTER { Valore val; val.cVal = '^'; $$ = con(&yyget_extra(scanner)->arena, AST_POSIX_PUNCT, val); }
				| T_KW_ANY T_KW_POSIX T_KW_WHITESPACE { Valore val; val.cVal = '.'; $$ = con(&yyget_extra(scanner)->arena, AST_POSIX_SPACE, val); }
				| T_KW_A T_KW_CHARACTER T_KW_OTHER T_KW_THAN T_KW_ANY T_KW_POSIX T_KW_WHITESPACE { Valore val; val.cVal = '^'; $$ = con(&yyget_extra(scanner)->arena, AST_POSIX_SPACE, val); }
				| T_KW_AN T_KW_UPPERCASE T_KW_LETTER { Valore val; val.cVal = '.'; $$ = con(&yyget_extra(scanner)->arena, AST_POSIX_UPPER, val); }
				| T_KW_A T_KW_NON_UPPERCASE T_KW_LETTER { Valore val; val.cVal = '^'; $$ = con(&yyget_extra(scanner)->arena, AST_POSIX_UPPER, val); }
				| T_KW_A T_KW_POSIX T_KW_ALPHANUMERIC T_KW_OR T_KW_UNDERSCORE T_KW_CHARACTER { Valore val; val.cVal = '.'; $$ = con(&yyget_extra(scanner)->arena, AST_POSIX_WORD, val); }
				| T_KW_A T_KW_CHARACTER T_KW_OTHER T_KW_THAN T_KW_ALPHANUMERIC T_KW_AND T_KW_UNDERSCORE { Valore val; val.cVal = '^'; $$ = con(&yyget_extra(scanner)->arena, AST_POSIX_WORD, val); }
				| T_KW_A T_KW_HEXADECIMAL T_KW_CHARACTER { Valore val; val.cVal = '.'; $$ = con(&yyget_extra(scanner)->arena, AST_POSIX_XDIGIT, val); }
				| T_KW_A T_KW_NON_HEXADECIMAL T_KW_CHARACTER { Valore val; val.cVal = '^'; $$ = con(&yyget_extra(scanner)->arena, AST_POSIX_XDIGIT, val); }
				;
nul:
				T_KW_A T_KW_NULL T_KW_CHARACTER
				{ Valore val; val.cVal = '\0'; $$ = con(&yyget_extra(scanner)->arena, AST_NUL, val); }
				;

octal:
				T_KW_A T_KW_CHARACTER T_KW_CORRESPONDING T_KW_TO T_KW_OCTAL T_KW_CODE T_OCTAL_STR
				{
					if (strtol($7, NULL, 8) > 0377)
					{
						yyerror(&@7, scanner, pTree, szInput, countGroups, "invalid octal code.\n");
						free($7);
						YYABORT;
					}
					$$ = conStr(&yyget_extra(scanner)->arena, AST_OCTAL, $7);
				}
				| T_KW_A T_KW_CHARACTER T_KW_CORRESPONDING T_KW_TO T_KW_OCTAL T_KW_CODE T_OCTAL_BRACE_STR
				{
					unsigned long cp;
					char *endp = NULL;
					errno = 0;
					cp = strtoul($7, &endp, 8);
					if (errno == ERANGE || cp > 0x10FFFFUL)
					{
						yyerror(&@7, scanner, pTree, szInput, countGroups, "invalid octal code.\n");
						free($7);
						YYABORT;
					}
					$$ = conStr(&yyget_extra(scanner)->arena, AST_OCTAL_BRACE, $7);
				}
				;

hex:
				T_KW_A T_KW_CHARACTER T_KW_CORRESPONDING T_KW_TO T_KW_HEXADECIMAL T_KW_CODE T_HEX
				{ $$ = conStr(&yyget_extra(scanner)->arena, AST_HEX, $7); }
				;

unicode:
				T_KW_A T_KW_CHARACTER T_KW_CORRESPONDING T_KW_TO T_KW_UNICODE T_KW_CODE T_HEX
				{
					if (strlen($7) > 4)
					{
						yyerror(&@7, scanner, pTree, szInput, countGroups, "invalid unicode code (must be <= 4 hex digits).\n");
						free($7);
						YYABORT;
					}
					$$ = conStr(&yyget_extra(scanner)->arena, AST_UNICODE, $7);
				}
				;

set:			positive_set { $$ = $1; } | negative_set { $$ = $1; } ;

positive_set:	T_KW_A T_KW_CHARACTER T_KW_IN T_KW_SET T_BEGIN_POS_SET set_items T_END_SET
				{ $$ = opr(&yyget_extra(scanner)->arena, AST_POSITIVE_SET, 1, $6); } ;

negative_set:	T_KW_A T_KW_CHARACTER T_KW_NOT T_KW_IN T_KW_SET T_BEGIN_POS_SET set_items T_END_SET
				{ $$ = opr(&yyget_extra(scanner)->arena, AST_NEGATIVE_SET, 1, $7); } ;

set_items:		set_item { $$ = $1; } | set_items T_COMMA set_item { $$ = opr(&yyget_extra(scanner)->arena, AST_SET_ITEMS, 2, $1, $3); } ;

range_endpoint:	char { $$ = $1; } | octal { $$ = $1; } | hex { $$ = $1; } | unicode { $$ = $1; } | nul { $$ = $1; } ;

set_item:		range { $$ = $1; } | range_endpoint { $$ = $1; } | posix_char { $$ = $1; } | any { $$ = $1; } | unicode_any { $$ = $1; } | unicode_prop { $$ = $1; } ;

range:
				T_KW_A T_KW_CHARACTER T_KW_BETWEEN range_endpoint T_KW_AND range_endpoint
				{ $$ = opr(&yyget_extra(scanner)->arena, AST_RANGE, 2, $4, $6); }
				| T_KW_A T_KW_CHARACTER T_KW_BETWEEN posix_char T_KW_AND posix_char
				{ $$ = opr(&yyget_extra(scanner)->arena, AST_RANGE, 2, $4, $6); }
				| T_KW_A T_KW_CHARACTER T_KW_BETWEEN posix_char T_KW_AND range_endpoint
				{ $$ = opr(&yyget_extra(scanner)->arena, AST_RANGE, 2, $4, $6); }
				| T_KW_A T_KW_CHARACTER T_KW_BETWEEN range_endpoint T_KW_AND posix_char
				{ $$ = opr(&yyget_extra(scanner)->arena, AST_RANGE, 2, $4, $6); }
				;
%%

void yyerror(YYLTYPE *locp, void *scanner, nodeType **pTree, char const *szInput, int *countGroups, char const *msg)
{
	int i;
	char *szLine;
	UNUSED(scanner); UNUSED(pTree); UNUSED(countGroups);
	fprintf(stderr, "Error line %d columns %d:%d -> %s\n", locp->first_line, locp->first_column, locp->last_column, msg);
	szLine = readLine(szInput, locp->first_line);
	if (!szLine)
		return;
	fprintf(stderr, "%s\n", szLine);
	for (i = 0; i < locp->first_column - 1; i++)
		fprintf(stderr, " ");
	for (i = 0; i <= (locp->last_column - locp->first_column); i++)
		fprintf(stderr, "^");
	fprintf(stderr, "\n");
	free(szLine);
}
