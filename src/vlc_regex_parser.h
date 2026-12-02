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

#ifndef VLC_REGEX_PARSER_H
#define VLC_REGEX_PARSER_H

#include <stddef.h>
#include "ast.h"

typedef struct _RegexNamedGroup
{
	const char *name;
	const int  *groupIds;
	int         count;
} RegexNamedGroup;

typedef struct _RegexAstResult
{
	AstArena arena;
	nodeType *root;
	int groupCount;
	const RegexNamedGroup *namedGroups;
	int namedGroupCount;
} RegexAstResult;

int vlcregex_parse(const char *pattern, size_t len,
                RegexAstResult *outResult, RegexError *outError);
void vlcregex_ast_free(RegexAstResult *result);

#endif // VLC_REGEX_PARSER_H 
