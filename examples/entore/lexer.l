/*
   Copyright (C) 2013-2026 Vincenzo Lo Cicero
   Author: Vincenzo Lo Cicero.
   e-mail: vincenzolocicero68@gmail.com

   This file is part of entore.

   entore is free software: you can redistribute it and/or modify
   it under the terms of the GNU General Public License as published by
   the Free Software Foundation, either version 3 of the License, or
   (at your option) any later version.

   entore is distributed in the hope that it will be useful,
   but WITHOUT ANY WARRANTY; without even the implied warranty of
   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
   GNU General Public License for more details.

   You should have received a copy of the GNU General Public License
   along with entore.  If not, see <http://gnu.org>.
*/

%option reentrant
%option extra-type="MyLexParam *"
%option bison-bridge
%option bison-locations
%option yylineno
%option nounput
%option noinput
%option noyywrap
%option noyyalloc
%option noyyrealloc
%option noyyfree
%option noread
%option nounistd
%option always-interactive
%option outfile="lexer.c" header-file="lexer.h"

%top{
#pragma GCC diagnostic ignored "-Wsign-compare"
}

%{
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <limits.h>
#include "ast.h"
#include "parser.h"

static int is_single_utf8_char(const char *s, int len)
{
	const unsigned char *u = (const unsigned char *)s;
	if (len == 1)
		return u[0] < 0x80;
	if (len == 2)
		return (u[0] >= 0xC2 && u[0] <= 0xDF) && ((u[1] & 0xC0) == 0x80);
	if (len == 3)
		return ((u[0] == 0xE0 && u[1] >= 0xA0 && u[1] <= 0xBF) ||
				(((u[0] >= 0xE1 && u[0] <= 0xEC) || u[0] == 0xEE || u[0] == 0xEF) && (u[1] & 0xC0) == 0x80) ||
				(u[0] == 0xED && u[1] >= 0x80 && u[1] <= 0x9F)) &&
			   ((u[2] & 0xC0) == 0x80);
	if (len == 4)
		return ((u[0] == 0xF0 && u[1] >= 0x90 && u[1] <= 0xBF) ||
				(u[0] >= 0xF1 && u[0] <= 0xF3 && (u[1] & 0xC0) == 0x80) ||
				(u[0] == 0xF4 && u[1] >= 0x80 && u[1] <= 0x8F)) &&
			   ((u[2] & 0xC0) == 0x80) && ((u[3] & 0xC0) == 0x80);
	return 0;
}

#define YY_EXIT_FAILURE ( (void)yyscanner, 2 )

#define YY_USER_ACTION yyget_lloc(yyscanner)->first_line = yyget_lloc(yyscanner)->last_line = yylineno; \
yyget_lloc(yyscanner)->first_column = yycolumn; yyget_lloc(yyscanner)->last_column = yycolumn+yyleng-1; \
yycolumn += yyleng;

static int parse_number(const char *s, int *pValue)
{
	long n;

	errno = 0;
	n = strtol(s, NULL, 10);
	if (errno == ERANGE || n > INT_MAX || n < -INT_MAX)
	{
		fprintf(stderr, "Error: number too large.\n");
		return 0;
	}
	*pValue = (int)n;
	return 1;
}
%}

%x string
%x comment
%x comment_sl
%x esadec
%x ottale

%%

[ ]						{}
[\t]					{yycolumn += 7;}
[\r\n]					{}
"//"					{BEGIN(comment_sl);}
"#"						{BEGIN(comment_sl);}
"'"						{return T_APICE;}
":"						{return T_COLON;}
"/"						{return T_DIV;}
<comment_sl>.			{}
<comment_sl>\n			{BEGIN(INITIAL);}
"/*"					{BEGIN(comment);}
<comment>[^*\n]*		{}
<comment>"*"+[^*/\n]*	{}
<comment>\n 			{}
<comment>"*"+"/"		{BEGIN(INITIAL);}
"absolute"				{return T_KW_ABSOLUTE;}
"alert"					{return T_KW_ALERT;}
"alphabetic"			{return T_KW_ALPHABETIC;}
"alphanumeric"			{return T_KW_ALPHANUMERIC;}
"and"					{return T_KW_AND;}
"any"					{return T_KW_ANY;}
"an"					{return T_KW_AN;}
"a"						{return T_KW_A;}
"ascii"					{return T_KW_ASCII;}
"assigned"				{return T_KW_ASSIGNED;}
"another"				{return T_KW_ANOTHER;}
"are"					{return T_KW_ARE;}
"as"					{return T_KW_AS;}
"at"					{return T_KW_AT;}
"be"					{return T_KW_BE;}
"both"					{return T_KW_BOTH;}
"atomic"				{return T_KW_ATOMIC;}
"backreference"			{return T_KW_BACKREFERENCE;}
"backspace"				{return T_KW_BACKSPACE;}
"backtracking"			{return T_KW_BACKTRACKING;}
"been"					{return T_KW_BEEN;}
"belonging"				{return T_KW_BELONGING;}
"between"				{return T_KW_BETWEEN;}
"block"					{return T_KW_BLOCK;}
"boundary"				{return T_KW_BOUNDARY;}
"bracket"				{return T_KW_BRACKET;}
"branch"				{return T_KW_BRANCH;}
"by"					{return T_KW_BY;}
"call"					{return T_KW_CALL;}
"capturing"				{return T_KW_CAPTURING;}
"carriage"				{return T_KW_CARRIAGE;}
"character"				{return T_KW_CHARACTER;}
"characters"			{return T_KW_CHARACTERS;}
"closing"				{return T_KW_CLOSING;}
"code"					{return T_KW_CODE;}
"combined"				{return T_KW_COMBINED;}
"combines"				{return T_KW_COMBINES;}
"combining"				{return T_KW_COMBINING;}
"condition"				{return T_KW_CONDITION;}
"connector"				{return T_KW_CONNECTOR;}
"control"				{return T_KW_CONTROL;}
"corresponding"			{return T_KW_CORRESPONDING;}
"currency"				{return T_KW_CURRENCY;}
"dash"					{return T_KW_DASH;}
"DEFINE"				{return T_KW_DEFINE;}
"digit"					{return T_KW_DIGIT;}
"else"					{return T_KW_ELSE;}
"empty"					{return T_KW_EMPTY;}
"encloses"				{return T_KW_ENCLOSES;}
"encoding"				{return T_KW_ENCODING;}
"end"					{return T_KW_END;}
"entire"				{return T_KW_ENTIRE;}
"escape"				{return T_KW_ESCAPE;}
"except"				{return T_KW_EXCEPT;}
"excluding"				{return T_KW_EXCLUDING;}
"exists"				{return T_KW_EXISTS;}
"expression"			{return T_KW_EXPRESSION;}
"extra"					{return T_KW_EXTRA;}
"feed"					{return T_KW_FEED;}
"flags"					{return T_KW_FLAGS;}
"followed"				{return T_KW_FOLLOWED;}
"for"					{return T_KW_FOR;}
"form"					{return T_KW_FORM;}
"formatting"			{return T_KW_FORMATTING;}
"from"					{return T_KW_FROM;}
"group"					{return T_KW_GROUP;}
"has"					{return T_KW_HAS;}
"hexadecimal"			{return T_KW_HEXADECIMAL;}
"horizontal"			{return T_KW_HORIZONTAL;}
"hyphen"				{return T_KW_HYPHEN;}
"ideograph"				{return T_KW_IDEOGRAPH;}
"ideographic"			{return T_KW_IDEOGRAPHIC;}
"if"					{return T_KW_IF;}
"in"					{return T_KW_IN;}
"indicator"				{return T_KW_INDICATOR;}
"intended"				{return T_KW_INTENDED;}
"invisible"				{return T_KW_INVISIBLE;}
"is"					{return T_KW_IS;}
"it"					{return T_KW_IT;}
"kind"					{return T_KW_KIND;}
"language"				{return T_KW_LANGUAGE;}
"Latin1"				{return T_KW_LATIN1;}
"lazy"					{return T_KW_LAZY;}
"least"					{return T_KW_LEAST;}
"letter-like"			{return T_KW_LETTER_LIKE;}
"letter"				{return T_KW_LETTER;}
"line"					{return T_KW_LINE;}
"lowercase"				{return T_KW_LOWERCASE;}
"marks"					{return T_KW_MARKS;}
"match"					{return T_KW_MATCH;}
"math"					{return T_KW_MATH;}
"modifier"				{return T_KW_MODIFIER;}
"more"					{return T_KW_MORE;}
"name"					{return T_KW_NAME;}
"neither"				{return T_KW_NEITHER;}
"newline"				{return T_KW_NEWLINE;}
"nine"					{return T_KW_NINE;}
"non-alphanumeric"		{return T_KW_NON_ALPHANUMERIC;}
"non-alphabetic"		{return T_KW_NON_ALPHABETIC;}
"non-ascii"				{return T_KW_NON_ASCII;}
"non-capturing"			{return T_KW_NON_CAPTURING;}
"non-control"			{return T_KW_NON_CONTROL;}
"non-hexadecimal"		{return T_KW_NON_HEXADECIMAL;}
"non-lowercase"			{return T_KW_NON_LOWERCASE;}
"non-numeric"			{return T_KW_NON_NUMERIC;}
"non-printable"			{return T_KW_NON_PRINTABLE;}
"non-punctuation"		{return T_KW_NON_PUNCTUATION;}
"non-uppercase"			{return T_KW_NON_UPPERCASE;}
"non-visible"			{return T_KW_NON_VISIBLE;}
"nor"					{return T_KW_NOR;}
"not"					{return T_KW_NOT;}
"no"					{return T_KW_NO;}
"null"					{return T_KW_NULL;}
"number"				{return T_KW_NUMBER;}
"numbers"				{return T_KW_NUMBERS;}
"numeric"				{return T_KW_NUMERIC;}
"octal"					{BEGIN(ottale); return T_KW_OCTAL;}
<ottale>[ \t]+			{}
<ottale>"code"			{return T_KW_CODE;}
<ottale>"{"[0-7]+"}"	{
							size_t len = (size_t)(yyleng - 2);
							yylval->strValue = (char*)malloc(len + 1);
							memcpy(yylval->strValue, yytext + 1, len);
							yylval->strValue[len] = '\0';
							BEGIN(INITIAL);
							return T_OCTAL_BRACE_STR;
						}
<ottale>[0-7]{1,3}		{
							yylval->strValue = (char*)malloc(strlen(yytext) + 1);
							strcpy(yylval->strValue, yytext);
							BEGIN(INITIAL);
							return T_OCTAL_STR;
						}
<ottale>.|\n			{BEGIN(INITIAL); return T_KW_UNKNOWN;}
"of"					{return T_KW_OF;}
"one"					{return T_KW_ONE;}
"only"					{return T_KW_ONLY;}
"on"					{return T_KW_ON;}
"opening"				{return T_KW_OPENING;}
"or"					{return T_KW_OR;}
"other"					{return T_KW_OTHER;}
"paragraph"				{return T_KW_PARAGRAPH;}
"perl"					{return T_KW_PERL;}
"point"					{return T_KW_POINT;}
"points"				{return T_KW_POINTS;}
"position"				{return T_KW_POSITION;}
"possessive"			{return T_KW_POSSESSIVE;}
"posix"					{return T_KW_POSIX;}
"preceded"				{return T_KW_PRECEDED;}
"printable"				{return T_KW_PRINTABLE;}
"private"				{return T_KW_PRIVATE;}
"punctuation"			{return T_KW_PUNCTUATION;}
"quote"					{return T_KW_QUOTE;}
"recursion"				{return T_KW_RECURSION;}
"relative"				{return T_KW_RELATIVE;}
"repetitions"			{return T_KW_REPETITIONS;}
"representable"			{return T_KW_REPRESENTABLE;}
"reserved"				{return T_KW_RESERVED;}
"reset"					{return T_KW_RESET;}
"returned"				{return T_KW_RETURNED;}
"return"				{return T_KW_RETURN;}
"script"				{return T_KW_SCRIPT;}
"scripts"				{return T_KW_SCRIPTS;}
"separator"				{return T_KW_SEPARATOR;}
"sequence"				{return T_KW_SEQUENCE;}
"set"					{return T_KW_SET;}
"single"				{return T_KW_SINGLE;}
"space"					{return T_KW_SPACE;}
"special"				{return T_KW_SPECIAL;}
"start"					{return T_KW_START;}
"string"				{return T_KW_STRING;}
"subscript"				{return T_KW_SUBSCRIPT;}
"superscript"			{return T_KW_SUPERSCRIPT;}
"surrogates"			{return T_KW_SURROGATES;}
"symbol"				{return T_KW_SYMBOL;}
"symbols"				{return T_KW_SYMBOLS;}
"tab"					{return T_KW_TAB;}
"takes"					{return T_KW_TAKES;}
"taking"				{return T_KW_TAKING;}
"than"					{return T_KW_THAN;}
"that"					{return T_KW_THAT;}
"then"					{return T_KW_THEN;}
"the"					{return T_KW_THE;}
"titlecase"				{return T_KW_TITLECASE;}
"to"					{return T_KW_TO;}
"underscore"			{return T_KW_UNDERSCORE;}
"unicode"				{return T_KW_UNICODE;}
"unit"					{return T_KW_UNIT;}
"universal"				{return T_KW_UNIVERSAL;}
"unused"				{return T_KW_UNUSED;}
"up"					{return T_KW_UP;}
"uppercase"				{return T_KW_UPPERCASE;}
"used"					{return T_KW_USED;}
"use"					{return T_KW_USE;}
"utf16"					{return T_KW_UTF16;}
"variant"				{return T_KW_VARIANT;}
"variants"				{return T_KW_VARIANTS;}
"vertical"				{return T_KW_VERTICAL;}
"visible"				{return T_KW_VISIBLE;}
"which"					{return T_KW_WHICH;}
"whitespace"			{return T_KW_WHITESPACE;}
"without"				{return T_KW_WITHOUT;}
"with"					{return T_KW_WITH;}
"word"					{return T_KW_WORD;}
"zero"					{return T_KW_ZERO;}

"{"						{BEGIN(esadec);}
<esadec>"}"				{BEGIN(INITIAL);}
<esadec>[0-9a-fA-F][0-9a-fA-F]*	{
							yylval->strValue = (char*)malloc(sizeof(char)*strlen(yytext)+1);
							strcpy(yylval->strValue, yytext);
							return T_HEX;
						}
<esadec>.				{return T_KW_UNKNOWN;}

[+-][0-9]+				{
							if (!parse_number(yytext, &(yylval->iValue)))
								return T_KW_UNKNOWN;
							return T_REL_INTEGER;
						}
[0-9]+					{
							if (!parse_number(yytext, &(yylval->iValue)))
								return T_KW_UNKNOWN;
							return T_INTEGER;
						}

I(n|s)[[:alnum:]_-]+	{
							char myBlock[256];
							int copyLen = yyleng;
							if (copyLen >= (int)sizeof(myBlock))
								copyLen = (int)sizeof(myBlock) - 1;
							memcpy(myBlock, yytext, copyLen);
							myBlock[copyLen] = '\0';
							yyextra->bFirstClass = 0;

							if (findUnicodeBlock(myBlock) != NULL)
							{
								yylval->strValue = (char*)malloc(strlen(myBlock) + 1);
								strcpy(yylval->strValue, myBlock);
								return T_UNICODE_BLOCK;
							}
							else if (isUnicodeScript(myBlock))
							{
								yylval->strValue = (char*)malloc(strlen(myBlock) + 1);
								strcpy(yylval->strValue, myBlock);
								return T_UNICODE_SCRIPT;
							}
							else
								return T_KW_UNKNOWN;
						}
[A-Z][[:alpha:]_]+		{
							char myScript[256];
							int copyLen = yyleng;
							if (copyLen >= (int)sizeof(myScript))
								copyLen = (int)sizeof(myScript) - 1;
							memcpy(myScript, yytext, copyLen);
							myScript[copyLen] = '\0';
							yyextra->bFirstClass = 0;

							if (isUnicodeScript(myScript))
							{
								yylval->strValue = (char*)malloc(strlen(myScript) + 1);
								strcpy(yylval->strValue, myScript);
								return T_UNICODE_SCRIPT;
							}
							else
								return T_KW_UNKNOWN;
						}
[A-Za-z_-]+				{
							return T_KW_UNKNOWN;
						}

"("						{return T_LPAREN;}
")"						{return T_RPAREN;}
","						{return T_COMMA;}
"[^"					{return T_BEGIN_NEG_SET;}
"["						{return T_BEGIN_POS_SET;}
"]"						{return T_END_SET;}

"\""					{
							BEGIN(string);
							yyextra->indexString = 0;
							yyextra->szString[0] = '\0';
						}
<string>"\\\""			{
							if (yyextra->indexString < (int)sizeof(yyextra->szString) - 1)
								yyextra->szString[yyextra->indexString++] = '"';
						}
<string>"\\\\"			{
							if (yyextra->indexString < (int)sizeof(yyextra->szString) - 1)
								yyextra->szString[yyextra->indexString++] = '\\';
						}
<string>"\""			{
							BEGIN(INITIAL);
							yyextra->szString[yyextra->indexString] = '\0';
							if (is_single_utf8_char(yyextra->szString, yyextra->indexString))
							{
								memcpy(yylval->utf8Value, yyextra->szString, yyextra->indexString + 1);
								yyextra->indexString = 0;
								return T_CHAR;
							}
							yylval->strValue = (char*)malloc(sizeof(char)*strlen(yyextra->szString)+1);
							strcpy(yylval->strValue, yyextra->szString);
							yyextra->indexString = 0;
							return T_STRING;
						}
<string>.				{
							if (yyextra->indexString < (int)sizeof(yyextra->szString) - 1)
								yyextra->szString[yyextra->indexString++] = yytext[0];
						}

%%

void *yyalloc(yy_size_t size, yyscan_t yyscanner)
{
	UNUSED(yyscanner);
	return (void *)malloc(size);
}

void *yyrealloc(void *ptr, yy_size_t size, yyscan_t yyscanner)
{
	UNUSED(yyscanner);
	return (void *)realloc((char *)ptr, size);
}

void yyfree(void *ptr, yyscan_t yyscanner)
{
	UNUSED(yyscanner);
	free((char *)ptr);
}
