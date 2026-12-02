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

#ifndef ARENA_H
#define ARENA_H

#include <stddef.h>

typedef union _ArenaMaxAlign
{
	long long ll;
	long double ld;
	void *p;
} ArenaMaxAlign;

typedef struct _ArenaBlock
{
	struct _ArenaBlock *next;
	size_t used;
	size_t cap;
	ArenaMaxAlign data[1];
} ArenaBlock;

typedef struct _AstArena
{
	ArenaBlock *head;
	size_t defaultBlockSize;
} AstArena;

void arenaInit(AstArena *pArena, size_t defaultBlockSize);
void *arenaAlloc(AstArena *pArena, size_t size);
char *arenaStrdup(AstArena *pArena, const char *s);
void arenaFree(AstArena *pArena);

#endif /* ARENA_H */
