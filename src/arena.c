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

#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "arena.h"

#define ARENA_ALIGN sizeof(ArenaMaxAlign)

static size_t align_up(size_t n)
{
	size_t rem = n % ARENA_ALIGN;
	if ( rem == 0 )
		return n;
	if ( n > SIZE_MAX - (ARENA_ALIGN - rem) )
		return 0;
	return n + (ARENA_ALIGN - rem);
}

void arenaInit(AstArena *pArena, size_t defaultBlockSize)
{
	pArena->head = NULL;
	pArena->defaultBlockSize = (defaultBlockSize >= 256U) ? defaultBlockSize : 4096U;
}

void *arenaAlloc(AstArena *pArena, size_t size)
{
	size_t aligned = align_up(size ? size : 1U);
	ArenaBlock *b = pArena->head;
	size_t cap;
	ArenaBlock *nb;
	unsigned char *base;

	if ( aligned == 0 )
		return NULL;

	if ( b && aligned <= b->cap - b->used )
	{
		base = (unsigned char *)b->data + b->used;
		b->used += aligned;
		return base;
	}

	cap = (aligned > pArena->defaultBlockSize) ? aligned : pArena->defaultBlockSize;
	if ( cap > SIZE_MAX - offsetof(ArenaBlock, data) )
		return NULL;

	nb = (ArenaBlock *)malloc(offsetof(ArenaBlock, data) + cap);
	if ( !nb )
		return NULL;

	nb->next = pArena->head;
	nb->used = aligned;
	nb->cap = cap;
	pArena->head = nb;

	return (unsigned char *)nb->data;
}

char *arenaStrdup(AstArena *pArena, const char *s)
{
	size_t len;
	char *dst;

	if ( !s )
		return NULL;
	len = strlen(s) + 1U;
	dst = (char *)arenaAlloc(pArena, len);
	if ( !dst )
		return NULL;
	memcpy(dst, s, len);
	return dst;
}

void arenaFree(AstArena *pArena)
{
	ArenaBlock *b = pArena->head;
	while ( b )
	{
		ArenaBlock *next = b->next;
		free(b);
		b = next;
	}
	pArena->head = NULL;
}
