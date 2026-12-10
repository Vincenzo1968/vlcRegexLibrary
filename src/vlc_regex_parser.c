/*
   Copyright (C) 2013-2026 Vincenzo Lo Cicero
   Author: Vincenzo Lo Cicero.
   e-mail: vincenzolocicero68@gmail.com
       
   This file is part of vlcRegexLibrary.

   vlcRegexLibrary is free software: you can redistribute it and/or modify
   it under the terms of the GNU General Public License as published by
   the Free Software Foundation, either version 3 of the License, or
   (at your option) any later version.

   vlcRegexLibrary is distributed in the hope that it will be useful,
   but WITHOUT ANY WARRANTY; without even the implied warranty of
   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
   GNU General Public License for more details.

   You should have received a copy of the GNU General Public License
   along with vlcRegexLibrary.  If not, see <http://www.gnu.org/licenses/>.
*/

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>
#include "vlcregex.h"
#include "parser.h"
#include "lexer.h"
#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#ifndef VERSION
#define VERSION "0.0.0"
#endif

const char *vlcregex_get_version(void)
{
	return VERSION;
}

void vlcregex_get_version_numbers(int32_t *major, int32_t *minor, int32_t *patch)
{
	if ( major ) *major = VLCREGEX_VERSION_MAJOR;
	if ( minor ) *minor = VLCREGEX_VERSION_MINOR;
	if ( patch ) *patch = VLCREGEX_VERSION_PATCH;
}

int vlcregex_is_compatible(int32_t req_major, int32_t req_minor, int32_t req_patch)
{
	if ( VLCREGEX_VERSION_MAJOR != req_major )
		return 0;
	if ( VLCREGEX_VERSION_MINOR > req_minor )
		return 1;
	if ( VLCREGEX_VERSION_MINOR < req_minor )
		return 0;
	return (VLCREGEX_VERSION_PATCH >= req_patch) ? 1 : 0;
}

int yyparse(void *scanner, nodeType **pTree, char const *szInput, int *countGroups);

static int validate_trailing_backslash(const char *s, size_t len, RegexError *err)
{
	size_t n = 0;
	int inQuote = 0;

	if ( !s )
	{
		if ( err )
		{
			err->hasError = 1;
			err->line = 1;
			err->firstColumn = 0;
			err->lastColumn = 0;
			snprintf(err->message, sizeof(err->message), "null regular expression.");
		}
		return 0;
	}
	if ( len == 0 )
		return 1;

	while ( n < len )
	{
		if ( inQuote )
		{
			if ( s[n] == '\\' && n + 1 < len && s[n + 1] == 'E' )
			{
				inQuote = 0;
				n += 2;
				continue;
			}
			n++;
			continue;
		}
		if ( s[n] != '\\' )
		{
			n++;
			continue;
		}
		if ( n + 1 >= len )
		{
			if ( err )
			{
				err->hasError = 1;
				err->line = 1;
				err->firstColumn = (int)n;
				err->lastColumn = (int)n;
				snprintf(err->message, sizeof(err->message),
				         "Trailing \"backslash\" character at end of pattern");
			}
			return 0;
		}
		if ( s[n + 1] == 'Q' )
		{
			inQuote = 1;
			n += 2;
			continue;
		}
		n += (s[n + 1] == 'c' && n + 2 < len) ? 3U : 2U;
	}
	return 1;
}

static int parse_r_digits(const char *s)
{
	long n = 0;
	const char *p;
	if ( !s || s[0] != 'R' || s[1] < '1' || s[1] > '9' )
		return 0;
	for ( p = s + 1; *p; p++ )
	{
		if ( *p < '0' || *p > '9' )
			return 0;
		if ( n > (INT_MAX - (*p - '0')) / 10L )
			return 0;
		n = n * 10L + (*p - '0');
	}
	return (int)n;
}

static int lookup_first_group_id(const MyLexParam *pParam, const char *name)
{
	int i;
	if ( !name )
		return 0;
	for ( i = 0; i < pParam->namedCount; i++ )
	{
		if ( strcmp(pParam->namedList[i].name, name) == 0 && pParam->namedList[i].count > 0 )
			return pParam->namedList[i].ids[0];
	}
	return 0;
}

// Iterative pass without recursion: resolves groupIds for nominal references.
static int resolve_named_refs_iter(nodeType *root, const MyLexParam *pParam, int maxGroups)
{
	size_t cap = 64;
	size_t sp = 0;
	nodeType **stack;

	if ( !root )
		return 1;

	stack = (nodeType **)malloc(cap * sizeof(nodeType *));
	if ( !stack )
		return 0;

	stack[sp++] = root;
	while ( sp > 0 )
	{
		nodeType *n = stack[--sp];
		if ( !n )
			continue;

		if ( n->type == typeCon )
		{
			if ( n->type1 == AST_NAMED_BACKREF ||
			     n->type1 == AST_NAMED_RECURSE ||
			     n->type1 == AST_COND_NAMED_RECURSE )
			{
				n->groupId = lookup_first_group_id(pParam, n->u.con.value.strVal);
			}
			else if ( n->type1 == AST_COND_GROUP_NAME )
			{
				int gid = lookup_first_group_id(pParam, n->u.con.value.strVal);
				if ( gid == 0 )
				{
					int rg = parse_r_digits(n->u.con.value.strVal);
					if ( rg > 0 && rg <= maxGroups )
						gid = rg;
				}
				n->groupId = gid;
			}
		}
		else if ( n->type == typeOpr )
		{
			int i;
			for ( i = 0; i < n->u.opr.nops; i++ )
			{
				if ( sp >= cap )
				{
					size_t newCap = cap * 2U;
					nodeType **tmp;
					if ( newCap < cap || newCap > SIZE_MAX / sizeof(nodeType *) )
					{
						free(stack);
						return 0;
					}
					tmp = (nodeType **)realloc(stack, newCap * sizeof(nodeType *));
					if ( !tmp )
					{
						free(stack);
						return 0;
					}
					stack = tmp;
					cap = newCap;
				}
				stack[sp++] = n->u.opr.op[i];
			}
		}
	}

	free(stack);
	return 1;
}

static void free_lex_param_temps(MyLexParam *pParam)
{
	int i;

	frFree(&pParam->fwdRefs);
	if ( pParam->pHT_NamedGroups )
	{
		htFree(pParam->pHT_NamedGroups);
		pParam->pHT_NamedGroups = NULL;
	}
	for ( i = 0; i < pParam->namedCount; i++ )
		free(pParam->namedList[i].ids);
	free(pParam->namedList);
	pParam->namedList = NULL;
	pParam->namedCount = 0;
	pParam->namedCap = 0;

	free(pParam->flagsStack);
	pParam->flagsStack = NULL;
	free(pParam->groupNames);
	pParam->groupNames = NULL;
	free(pParam->xStack);
	pParam->xStack = NULL;
}

int vlcregex_parse(const char *pattern, size_t len,
                RegexAstResult *outResult, RegexError *outError)
{
	yyscan_t scanner = NULL;
	nodeType *pTree = NULL;
	MyLexParam lexParam;
	RegexError localErr;
	int countGroups = 0;
	int ret;
	int i;
	int ok = 0;
	RegexNamedGroup *ngArr = NULL;

	if ( !outResult )
		return 0;

	memset(outResult, 0, sizeof(*outResult));
	memset(&localErr, 0, sizeof(localErr));
	if ( outError )
		memset(outError, 0, sizeof(*outError));

	if ( !validate_trailing_backslash(pattern, len, outError ? outError : &localErr) )
		return 0;

	memset(&lexParam, 0, sizeof(lexParam));
	lexParam.bFirstClass = 1;
	lexParam.pError = outError ? outError : &localErr;
	frInit(&lexParam.fwdRefs);
	arenaInit(&lexParam.arena, 4096);

	lexParam.pHT_NamedGroups = (HashTable **)calloc(HT_SIZE, sizeof(HashTable *));
	if ( !lexParam.pHT_NamedGroups )
	{
		lexParam.pError->hasError = 1;
		snprintf(lexParam.pError->message, sizeof(lexParam.pError->message), "out of memory.");
		goto cleanup;
	}

	if ( yylex_init_extra(&lexParam, &scanner) != 0 )
	{
		lexParam.pError->hasError = 1;
		snprintf(lexParam.pError->message, sizeof(lexParam.pError->message), "failed to initialize scanner.");
		goto cleanup;
	}

	if ( len > (size_t)INT_MAX )
	{
		lexParam.pError->hasError = 1;
		snprintf(lexParam.pError->message, sizeof(lexParam.pError->message), "pattern is too long.");
		goto cleanup;
	}

	yy_scan_bytes(pattern, (int)len, scanner);
	yyset_lineno(1, scanner);
	yyset_column(0, scanner);

	ret = yyparse(scanner, &pTree, NULL, &countGroups);
	if ( ret != 0 || pTree == NULL )
		goto cleanup;

	if ( !resolve_named_refs_iter(pTree, &lexParam, countGroups) )
	{
		lexParam.pError->hasError = 1;
		snprintf(lexParam.pError->message, sizeof(lexParam.pError->message), "out of memory.");
		goto cleanup;
	}

	if ( lexParam.namedCount > 0 )
	{
		ngArr = (RegexNamedGroup *)arenaAlloc(&lexParam.arena,
		                                      (size_t)lexParam.namedCount * sizeof(RegexNamedGroup));
		if ( !ngArr )
		{
			lexParam.pError->hasError = 1;
			snprintf(lexParam.pError->message, sizeof(lexParam.pError->message), "out of memory.");
			goto cleanup;
		}
		for ( i = 0; i < lexParam.namedCount; i++ )
		{
			int cnt = lexParam.namedList[i].count;
			int *idsCopy = (int *)arenaAlloc(&lexParam.arena, (size_t)cnt * sizeof(int));
			if ( !idsCopy )
			{
				lexParam.pError->hasError = 1;
				snprintf(lexParam.pError->message, sizeof(lexParam.pError->message), "out of memory.");
				goto cleanup;
			}
			memcpy(idsCopy, lexParam.namedList[i].ids, (size_t)cnt * sizeof(int));
			ngArr[i].name = lexParam.namedList[i].name;
			ngArr[i].groupIds = idsCopy;
			ngArr[i].count = cnt;
		}
	}

	outResult->arena = lexParam.arena;
	outResult->root = pTree;
	outResult->groupCount = countGroups;
	outResult->namedGroups = ngArr;
	outResult->namedGroupCount = lexParam.namedCount;
	lexParam.arena.head = NULL; // ownership transferred to outResult
	ok = 1;

cleanup:
	free_lex_param_temps(&lexParam);
	if ( scanner )
		yylex_destroy(scanner);
	arenaFree(&lexParam.arena);
	return ok;
}

void vlcregex_ast_free(RegexAstResult *result)
{
	if ( !result )
		return;
	arenaFree(&result->arena);
	memset(result, 0, sizeof(*result));
}
