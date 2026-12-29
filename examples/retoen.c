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

#include <vlcregex/vlcregex.h>

void printUnicodeProperties(int prop, int pos)
{
	char szNeg[256];

	if (pos)
		strcpy(szNeg, " : ");
	else
		strcpy(szNeg, " other than ");

	fprintf(stdout, "a unicode character");
	switch (prop)
	{
	case UPROP_Letter:
		fprintf(stdout, "%sany kind of letter from any language", szNeg);
		break;
	case UPROP_Lowercase_Letter:
		fprintf(stdout, "%sa lowercase letter that has an uppercase variant", szNeg);
		break;
	case UPROP_Uppercase_Letter:
		fprintf(stdout, "%san uppercase letter that has a lowercase variant", szNeg);
		break;
	case UPROP_Titlecase_Letter:
		fprintf(stdout, "%sa titlecase letter /*(only title forms, such as ǅ, not regular uppercase)*/", szNeg);
		break;
	case UPROP_Cased_Letter:
		fprintf(stdout, "%sa letter that exists in both lowercase and uppercase variants", szNeg);
		break;
	case UPROP_Modifier_Letter:
		fprintf(stdout, "%sa special character used as a letter", szNeg);
		break;
	case UPROP_Other_Letter:
		fprintf(stdout, "%sa letter or ideograph that has no lowercase/uppercase variants", szNeg);
		break;
	case UPROP_Mark:
		fprintf(stdout, "%sa character intended to be combined with another /*(accent, diaeresis, etc.)*/", szNeg);
		break;
	case UPROP_Non_Spacing_Mark:
		fprintf(stdout, "%sa character intended to be combined with another without taking extra space /*(accent, diaeresis, etc.)*/ ", szNeg);
		break;
	case UPROP_Spacing_Combining_Mark:
		fprintf(stdout, "%sa character intended to be combined with another that takes extra space /*(vowel signs in many Eastern languages)*/", szNeg);
		break;
	case UPROP_Enclosing_Mark:
		fprintf(stdout, "%sa character that encloses the character it combines with /*(circle, square, keycap, etc.)*/", szNeg);
		break;
	case UPROP_Separator:
		fprintf(stdout, "%sany kind of whitespace or invisible separator", szNeg);
		break;
	case UPROP_Space_Separator:
		fprintf(stdout, "%san invisible separator character that takes up space", szNeg);
		break;
	case UPROP_Line_Separator:
		fprintf(stdout, "%sa line separator /*U+2028*/", szNeg);
		break;
	case UPROP_Paragraph_Separator:
		fprintf(stdout, "%sa paragraph separator /*U+2029*/", szNeg);
		break;
	case UPROP_Symbol:
		fprintf(stdout, "%sany symbol /*(math symbols, currency symbols, decorative signs, etc.)*/", szNeg);
		break;
	case UPROP_Math_Symbol:
		fprintf(stdout, "%sany math symbol", szNeg);
		break;
	case UPROP_Currency_Symbol:
		fprintf(stdout, "%sany currency symbol", szNeg);
		break;
	case UPROP_Modifier_Symbol:
		fprintf(stdout, "%sa modifier symbol /*(used as a standalone character, such as ^ or ¨)*/", szNeg);
		break;
	case UPROP_Other_Symbol:
		fprintf(stdout, "%sother symbols that are not math, currency, or modifier symbols", szNeg);
		break;
	case UPROP_Number:
		fprintf(stdout, "%sany kind of numeric character in any script", szNeg);
		break;
	case UPROP_Decimal_Digit_Number:
		fprintf(stdout, "%sa digit from zero to nine in any script except ideographic scripts", szNeg);
		break;
	case UPROP_Letter_Number:
		fprintf(stdout, "%sa letter-like number /*(such as a Roman numeral)*/", szNeg);
		break;
	case UPROP_Other_Number:
		fprintf(stdout, "%sa superscript or subscript digit or a number other than a digit from zero to nine /*(excluding numbers from ideographic scripts)*/", szNeg);
		break;
	case UPROP_Punctuation:
		fprintf(stdout, "%sany punctuation character", szNeg);
		break;
	case UPROP_Dash_Punctuation:
		fprintf(stdout, "%sany kind of dash or hyphen", szNeg);
		break;
	case UPROP_Open_Punctuation:
		fprintf(stdout, "%sany kind of opening bracket", szNeg);
		break;
	case UPROP_Close_Punctuation:
		fprintf(stdout, "%sany kind of closing bracket", szNeg);
		break;
	case UPROP_Initial_Punctuation:
		fprintf(stdout, "%sany kind of opening quote", szNeg);
		break;
	case UPROP_Final_Punctuation:
		fprintf(stdout, "%sany kind of closing quote", szNeg);
		break;
	case UPROP_Connector_Punctuation:
		fprintf(stdout, "%sa connector character /*(such as an underscore connecting words)*/", szNeg);
		break;
	case UPROP_Other_Punctuation:
		fprintf(stdout, "%sany kind of punctuation character other than a dash, bracket, quote, or connector", szNeg);
		break;
	case UPROP_Other:
		fprintf(stdout, "%sinvisible control characters and unused code points", szNeg);
		break;
	case UPROP_Control:
		fprintf(stdout, "%san ascii /*0x00-0x1F*/ or Latin1 /*0x80-0x9F*/ control character", szNeg);
		break;
	case UPROP_Format:
		fprintf(stdout, "%san invisible formatting indicator", szNeg);
		break;
	case UPROP_Private_Use:
		fprintf(stdout, "%sreserved for private use", szNeg);
		break;
	case UPROP_Surrogate:
		fprintf(stdout, "%ssurrogates in utf16 encoding", szNeg);
		break;
	case UPROP_Unassigned:
		fprintf(stdout, "%sany code point to which no character has been assigned", szNeg);
		break;
	case UPROP_Any:
		fprintf(stdout, "%sany unicode character /*(including newline)*/", szNeg);
		break;
	case UPROP_Xan:
		fprintf(stdout, "%sany alphanumeric unicode character /*(letters or digits)*/", szNeg);
		break;
	case UPROP_Xps:
		fprintf(stdout, "%sany posix unicode whitespace", szNeg);
		break;
	case UPROP_Xsp:
		fprintf(stdout, "%sany perl unicode whitespace", szNeg);
		break;
	case UPROP_Xuc:
		fprintf(stdout, "%sany character representable with universal character name /*(UCN)*/", szNeg);
		break;
	case UPROP_Xwd:
		fprintf(stdout, "%sany perl unicode word character /*(letters, digits, combining marks, or connectors)*/", szNeg);
		break;
	}
}

/* "N", "N a M" oppure "almeno N" ripetizioni di op[2] */
static void printRepRange(nodeType *pTree, TranslateParams *pParams)
{
	if (pTree->u.opr.op[1]->u.con.value.iVal < 0)
	{
		fprintf(stdout, "at least ");
		translate(pTree->u.opr.op[0], pParams);
	}
	else if (pTree->u.opr.op[0]->u.con.value.iVal == pTree->u.opr.op[1]->u.con.value.iVal)
	{
		translate(pTree->u.opr.op[0], pParams);
	}
	else
	{
		translate(pTree->u.opr.op[0], pParams);
		fprintf(stdout, " to ");
		translate(pTree->u.opr.op[1], pParams);
	}
	fprintf(stdout, " repetitions of ");
	translate(pTree->u.opr.op[2], pParams);
}

static void printFlagsComment(const char *flags)
{
	int i = 0;
	int neg = 0;
	int first = 1;

	fprintf(stdout, " /*(");
	while (flags[i])
	{
		if (flags[i] == '-')
		{
			neg = 1;
			i++;
			continue;
		}
		if (!first)
			fprintf(stdout, ", ");
		first = 0;
		if (neg)
			fprintf(stdout, "disable ");
		switch (flags[i])
		{
		case 'i':
			fprintf(stdout, "case-insensitive");
			break;
		case 'm':
			fprintf(stdout, "multiline");
			break;
		case 's':
			fprintf(stdout, "dot matches newline");
			break;
		case 'x':
			fprintf(stdout, "extended mode");
			break;
		case 'U':
			fprintf(stdout, "ungreedy quantifiers");
			break;
		case 'J':
			fprintf(stdout, "duplicate group names");
			break;
		}
		i++;
	}
	fprintf(stdout, ")*/");
}

void translate(nodeType *pTree, TranslateParams *pParams)
{
	if (!pTree)
		return;

	switch (pTree->type)
	{
	case typeCon:
		if (pTree->type1 == AST_CHAR)
		{
			const char *s = pTree->u.con.value.utf8Val;
			if (s[1] == '\0')
			{
				char c = s[0];
				int needEscape = 0;
				if (!pParams->bInSet)
				{
					switch (c)
					{
					case '.':
					case '*':
					case '+':
					case '?':
					case '(':
					case ')':
					case '[':
					case ']':
					case '{':
					case '}':
					case '|':
					case '^':
					case '$':
					case '\\':
						needEscape = 1;
						break;
					}
				}
				if (c == '\\' || c == '"')
					needEscape = 1;
				if (needEscape)
					fprintf(stdout, "\"\\%c\"", c);
				else
					fprintf(stdout, "\"%c\"", c);
			}
			else
			{
				fprintf(stdout, "\"%s\"", s);
			}
		}
		else if (pTree->type1 == AST_CONTROL_CHAR)
		{
			char c = pTree->u.con.value.cVal;
			/* virgolette e barra vanno protette all'interno della stringa */
			fprintf(stdout, "an ascii control character \"%s%c\"", (c == '"' || c == '\\') ? "\\" : "", c);
		}
		else if (pTree->type1 == AST_RECURSE)
		{
			if (pTree->u.con.value.iVal == 0)
				fprintf(stdout, "recursion on the entire expression");
			else
				fprintf(stdout, "call to group %d", pTree->u.con.value.iVal);
		}
		else if (pTree->type1 == AST_REL_RECURSE)
		{
			fprintf(stdout, "call to relative group %+d", pTree->u.con.value.iVal);
		}
		else if (pTree->type1 == AST_NAMED_RECURSE)
		{
			fprintf(stdout, "call to group \"%s\"", pTree->u.con.value.strVal);
		}
		else if (pTree->type1 == AST_BACKTRACK_VERB)
		{
			const char *s = pTree->u.con.value.strVal;
			const char *colon = strchr(s, ':');

			if (!colon)
				fprintf(stdout, "backtracking control \"%s\"", s);
			else
			{
				fprintf(stdout, "backtracking control \"%.*s\" with name \"", (int)(colon - s), s);
				for (s = colon + 1; *s; s++)
				{
					/* virgolette e barra vanno protette all'interno della stringa */
					if (*s == '"' || *s == '\\')
						fputc('\\', stdout);
					fputc(*s, stdout);
				}
				fputc('"', stdout);
			}
		}
		else if (pTree->type1 == AST_COND_GROUP_NUM)
		{
			fprintf(stdout, "group %d", pTree->u.con.value.iVal);
		}
		else if (pTree->type1 == AST_COND_GROUP_REL)
		{
			fprintf(stdout, "relative group %+d", pTree->u.con.value.iVal);
		}
		else if (pTree->type1 == AST_COND_GROUP_NAME)
		{
			fprintf(stdout, "group \"%s\"", pTree->u.con.value.strVal);
		}
		else if (pTree->type1 == AST_COND_RECURSE)
		{
			fprintf(stdout, "recursion");
		}
		else if (pTree->type1 == AST_COND_NAMED_RECURSE)
		{
			fprintf(stdout, "group recursion \"%s\"", pTree->u.con.value.strVal);
		}
		else if (pTree->type1 == AST_COND_DEFINE)
		{
			fprintf(stdout, "DEFINE");
		}
		else if (pTree->type1 == AST_NAMED_BACKREF)
		{
			fprintf(stdout, "backreference to group \"%s\" /*(the same text captured by group \"%s\")*/",
					pTree->u.con.value.strVal, pTree->u.con.value.strVal);
		}
		else if (pTree->type1 == AST_INLINE_FLAGS)
		{
			fprintf(stdout, "flags \"%s\"", pTree->u.con.value.strVal);
			printFlagsComment(pTree->u.con.value.strVal);
		}
		else if (pTree->type1 == AST_ANCHOR_STR_BEGIN)
		{
			fprintf(stdout, "absolute start of the string");
		}
		else if (pTree->type1 == AST_KAPPA)
		{
			fprintf(stdout, "start of the returned match /*(\\K: what precedes is not part of the match)*/");
		}
		else if (pTree->type1 == AST_ANCHOR_BEGIN)
		{
			fprintf(stdout, "start of the line /*(or string)*/");
		}
		else if (pTree->type1 == AST_ANCHOR_END)
		{
			fprintf(stdout, "end of the line /*(or string)*/");
		}
		else if (pTree->type1 == AST_ANCHOR_STR_BEGIN)
		{
			fprintf(stdout, "absolute start of the string");
		}
		else if (pTree->type1 == AST_ANCHOR_STR_END)
		{
			fprintf(stdout, "absolute end of the string");
		}
		else if (pTree->type1 == AST_ANCHOR_STR_END_NL)
		{
			fprintf(stdout, "end of the string /*(or before the final newline)*/");
		}
		else if (pTree->type1 == AST_ANCHOR_STR_END)
		{
			fprintf(stdout, "absolute end of the string");
		}
		else if (pTree->type1 == AST_ANCHOR_STR_END_NL)
		{
			fprintf(stdout, "end of the string /*(or before the final newline)*/");
		}
		else if (pTree->type1 == AST_ANY)
		{
			fprintf(stdout, "any character except newline");
		}
		else if (pTree->type1 == AST_UNICODE_ANY)
		{
			fprintf(stdout, "any unicode character /*(a grapheme: the character with any combining marks, including newline)*/");
		}
		else if (pTree->type1 == AST_CODE_UNIT)
		{
			fprintf(stdout, "a single code unit /*(\\C: one byte in UTF-8)*/");
		}
		else if (pTree->type1 == AST_UNICODE_SCRIPT)
		{
			fprintf(stdout, "a unicode character belonging to script %s", pTree->u.con.value.strVal);
		}
		else if (pTree->type1 == AST_UNICODE_SCRIPT_NEG)
		{
			fprintf(stdout, "a unicode character not belonging to script %s", pTree->u.con.value.strVal);
		}
		else if (pTree->type1 == AST_UNICODE_BLOCK)
		{
			const UnicodeBlockInfo *pInfo = findUnicodeBlock(pTree->u.con.value.strVal);
			if (pInfo)
				fprintf(stdout, "a unicode character in block %s /*(from %s to %s)*/", pInfo->name, pInfo->from, pInfo->to);
			else
				fprintf(stdout, "a unicode character in block %s", pTree->u.con.value.strVal);
		}
		else if (pTree->type1 == AST_UNICODE_BLOCK_NEG)
		{
			const UnicodeBlockInfo *pInfo = findUnicodeBlock(pTree->u.con.value.strVal);
			if (pInfo)
				fprintf(stdout, "a unicode character not in block %s /*(from %s to %s)*/", pInfo->name, pInfo->from, pInfo->to);
			else
				fprintf(stdout, "a unicode character not in block %s", pTree->u.con.value.strVal);
		}
		else if (pTree->type1 == AST_POSIX_ALNUM)
		{
			if (pTree->u.con.value.cVal != '^')
				fprintf(stdout, "an alphanumeric character");
			else
				fprintf(stdout, "a non-alphanumeric character");
		}
		else if (pTree->type1 == AST_POSIX_ALPHA)
		{
			if (pTree->u.con.value.cVal != '^')
				fprintf(stdout, "an alphabetic character");
			else
				fprintf(stdout, "a non-alphabetic character");
		}
		else if (pTree->type1 == AST_POSIX_ASCII)
		{
			if (pTree->u.con.value.cVal != '^')
				fprintf(stdout, "an ascii character");
			else
				fprintf(stdout, "a non-ascii character");
		}
		else if (pTree->type1 == AST_POSIX_BLANK)
		{
			if (pTree->u.con.value.cVal != '^')
				fprintf(stdout, "a space or tab character");
			else
				fprintf(stdout, "a character other than space and tab");
		}
		else if (pTree->type1 == AST_POSIX_CNTRL)
		{
			if (pTree->u.con.value.cVal != '^')
				fprintf(stdout, "a control character");
			else
				fprintf(stdout, "a non-control character");
		}
		else if (pTree->type1 == AST_POSIX_DIGIT)
		{
			if (pTree->u.con.value.cVal != '^')
				fprintf(stdout, "a numeric character");
			else
				fprintf(stdout, "a non-numeric character");
		}
		else if (pTree->type1 == AST_POSIX_GRAPH)
		{
			if (pTree->u.con.value.cVal != '^')
				fprintf(stdout, "a visible character");
			else
				fprintf(stdout, "a non-visible character");
		}
		else if (pTree->type1 == AST_POSIX_LOWER)
		{
			if (pTree->u.con.value.cVal != '^')
				fprintf(stdout, "a lowercase letter");
			else
				fprintf(stdout, "a non-lowercase letter");
		}
		else if (pTree->type1 == AST_POSIX_PRINT)
		{
			if (pTree->u.con.value.cVal != '^')
				fprintf(stdout, "a printable character");
			else
				fprintf(stdout, "a non-printable character");
		}
		else if (pTree->type1 == AST_POSIX_PUNCT)
		{
			if (pTree->u.con.value.cVal != '^')
				fprintf(stdout, "a punctuation character");
			else
				fprintf(stdout, "a non-punctuation character");
		}
		else if (pTree->type1 == AST_POSIX_SPACE)
		{
			if (pTree->u.con.value.cVal != '^')
				fprintf(stdout, "any posix whitespace /*(including newline)*/");
			else
				fprintf(stdout, "a character other than any posix whitespace /*(including newline)*/");
		}
		else if (pTree->type1 == AST_POSIX_UPPER)
		{
			if (pTree->u.con.value.cVal != '^')
				fprintf(stdout, "an uppercase letter");
			else
				fprintf(stdout, "a non-uppercase letter");
		}
		else if (pTree->type1 == AST_POSIX_WORD)
		{
			if (pTree->u.con.value.cVal != '^')
				fprintf(stdout, "an alphanumeric or underscore character");
			else
				fprintf(stdout, "a character other than alphanumeric and underscore");
		}
		else if (pTree->type1 == AST_POSIX_XDIGIT)
		{
			if (pTree->u.con.value.cVal != '^')
				fprintf(stdout, "a hexadecimal character");
			else
				fprintf(stdout, "a non-hexadecimal character");
		}
		else if (pTree->type1 == AST_INTEGER)
		{
			fprintf(stdout, "%d", pTree->u.con.value.iVal);
		}
		else if (pTree->type1 == AST_OCTAL)
		{
			fprintf(stdout, "a character corresponding to octal code %s", pTree->u.con.value.strVal);
		}
		else if (pTree->type1 == AST_OCTAL_BRACE)
		{
			fprintf(stdout, "a character corresponding to octal code {%s}", pTree->u.con.value.strVal);
		}
		else if (pTree->type1 == AST_NEWLINE_SEQ)
		{
			fprintf(stdout, "a newline sequence");
		}
		else if (pTree->type1 == AST_NON_NEWLINE)
		{
			fprintf(stdout, "a character other than newline");
		}
		else if (pTree->type1 == AST_HEX)
		{
			fprintf(stdout, "a character corresponding to hexadecimal code {%s}", pTree->u.con.value.strVal);
		}
		else if (pTree->type1 == AST_UNICODE)
		{
			fprintf(stdout, "a character corresponding to unicode code {%s}", pTree->u.con.value.strVal);
		}
		else if (pTree->type1 == AST_UNICODE_PROP)
		{
			if (pTree->u.con.value.iVal < 0)
				printUnicodeProperties(-pTree->u.con.value.iVal, 0);
			else
				printUnicodeProperties(pTree->u.con.value.iVal, 1);
		}
		else if (pTree->type1 == AST_NUL)
		{
			fprintf(stdout, "a null character /*(NUL byte)*/");
		}
		else if (pTree->type1 == AST_BACKREF)
		{
			fprintf(stdout, "group %d /*(the same text captured by group %d)*/", pTree->u.con.value.iVal, pTree->u.con.value.iVal);
		}
		else if (pTree->type1 == AST_EMPTY)
		{
			fprintf(stdout, "empty");
		}
		else if (pTree->type1 == AST_SPECIALCHAR)
		{
			switch (pTree->u.con.value.cVal)
			{
			case 't':
				fprintf(stdout, "a tab character");
				break;
			case 'v':
				fprintf(stdout, "a vertical tab character");
				break;
			case 'r':
				fprintf(stdout, "a carriage return character");
				break;
			case 'n':
				fprintf(stdout, "a newline character");
				break;
			case 'f':
				fprintf(stdout, "a form feed character");
				break;
			case 'a':
				fprintf(stdout, "an alert character /*(sound: BEL)*/");
				break;
			case 'e':
				fprintf(stdout, "an escape character /*(ESC)*/");
				break;
			case '<':
				if (!pParams->bInSet)
					fprintf(stdout, "a word start /*(a position: consumes no characters)*/");
				else
					fprintf(stdout, "\"<\"");
				break;
			case '>':
				if (!pParams->bInSet)
					fprintf(stdout, "a word end /*(a position: consumes no characters)*/");
				else
					fprintf(stdout, "\">\"");
				break;
			case 'b':
				if (!pParams->bInSet)
					fprintf(stdout, "a word boundary /*(the position where a word begins or ends: consumes no characters)*/");
				else
					fprintf(stdout, "a backspace character");
				break;
			case 'B':
				if (!pParams->bInSet)
					fprintf(stdout, "a position that is not a word boundary");
				else
					fprintf(stdout, "\"B\"");
				break;
			case 'h':
				fprintf(stdout, "a horizontal whitespace");
				break;
			case 'H':
				fprintf(stdout, "a character other than horizontal whitespace");
				break;
			case 'V':
				fprintf(stdout, "a character other than vertical whitespace");
				break;
			case 'd':
				fprintf(stdout, "a numeric character");
				break;
			case 'D':
				fprintf(stdout, "a non-numeric character");
				break;
			case 's':
				fprintf(stdout, "any whitespace /*(tab, carriage return, etc.)*/");
				break;
			case 'S':
				fprintf(stdout, "any character except whitespace /*(tabs, carriage return, etc.)*/");
				break;
			case 'w':
				fprintf(stdout, "an alphanumeric or underscore character");
				break;
			case 'W':
				fprintf(stdout, "a character that is neither alphanumeric nor underscore");
				break;
			}
		}
		return;
	case typeOpr:
	{
		switch (pTree->u.opr.oper)
		{
		case AST_OR:
			translate(pTree->u.opr.op[0], pParams);
			fprintf(stdout, "\nor\n");
			translate(pTree->u.opr.op[1], pParams);
			return;
		case AST_REL_BACKREF:
			fprintf(stdout, "relative group %+d /*(the same text captured by group %d)*/",
					pTree->u.opr.op[0]->u.con.value.iVal, pTree->u.opr.op[1]->u.con.value.iVal);
			return;
		case AST_CONCATENATION:
			translate(pTree->u.opr.op[0], pParams);
			if (!(pTree->u.opr.op[1]->type == typeOpr &&
				  (pTree->u.opr.op[1]->u.opr.oper == AST_POSITIVE_LOOKAHEAD ||
				   pTree->u.opr.op[1]->u.opr.oper == AST_NEGATIVE_LOOKAHEAD ||
				   pTree->u.opr.op[1]->u.opr.oper == AST_POSITIVE_LOOKBEHIND ||
				   pTree->u.opr.op[1]->u.opr.oper == AST_NEGATIVE_LOOKBEHIND)))
			{
				fprintf(stdout, "\nfollowed by ");
			}
			translate(pTree->u.opr.op[1], pParams);
			return;
		case AST_STAR:
			fprintf(stdout, "zero or more ");
			translate(pTree->u.opr.op[0], pParams);
			return;
		case AST_PLUS:
			fprintf(stdout, "one or more ");
			translate(pTree->u.opr.op[0], pParams);
			return;
		case AST_QUESTION:
			fprintf(stdout, "zero or one ");
			translate(pTree->u.opr.op[0], pParams);
			return;
		case AST_REPRANGE:
			printRepRange(pTree, pParams);
			return;
		case AST_LAZY_STAR:
			fprintf(stdout, "zero or more ");
			translate(pTree->u.opr.op[0], pParams);
			fprintf(stdout, " lazy /*(up to the nearest match)*/");
			return;
		case AST_LAZY_PLUS:
			fprintf(stdout, "one or more ");
			translate(pTree->u.opr.op[0], pParams);
			fprintf(stdout, " lazy /*(up to the nearest match)*/");
			return;
		case AST_LAZY_QUESTION:
			fprintf(stdout, "zero or one ");
			translate(pTree->u.opr.op[0], pParams);
			fprintf(stdout, " lazy /*(up to the nearest match)*/");
			return;
		case AST_LAZY_REPRANGE:
			printRepRange(pTree, pParams);
			fprintf(stdout, " lazy /*(up to the nearest match)*/");
			return;
		case AST_POSSESSIVE_STAR:
			fprintf(stdout, "zero or more ");
			translate(pTree->u.opr.op[0], pParams);
			fprintf(stdout, " possessive /*(does not give back already matched characters: no backtracking)*/");
			return;
		case AST_POSSESSIVE_PLUS:
			fprintf(stdout, "one or more ");
			translate(pTree->u.opr.op[0], pParams);
			fprintf(stdout, " possessive /*(does not give back already matched characters: no backtracking)*/");
			return;
		case AST_POSSESSIVE_QUESTION:
			fprintf(stdout, "zero or one ");
			translate(pTree->u.opr.op[0], pParams);
			fprintf(stdout, " possessive /*(does not give back already matched characters: no backtracking)*/");
			return;
		case AST_POSSESSIVE_REPRANGE:
			printRepRange(pTree, pParams);
			fprintf(stdout, " possessive /*(does not give back already matched characters: no backtracking)*/");
			return;
		case AST_NONCAP_GROUP:
			fprintf(stdout, "\nnon-capturing group (\n");
			translate(pTree->u.opr.op[0], pParams);
			fprintf(stdout, "\n) ");
			return;
		case AST_GROUP:
			fprintf(stdout, "\n(\n");
			translate(pTree->u.opr.op[0], pParams);
			fprintf(stdout, "\n) ");
			return;
		case AST_NAMED_GROUP:
			fprintf(stdout, "\ngroup \"%s\" (\n", pTree->u.opr.op[0]->u.con.value.strVal);
			translate(pTree->u.opr.op[1], pParams);
			fprintf(stdout, "\n) ");
			return;
		case AST_FLAGS_GROUP:
			fprintf(stdout, "\ngroup with flags \"%s\"", pTree->u.opr.op[0]->u.con.value.strVal);
			printFlagsComment(pTree->u.opr.op[0]->u.con.value.strVal);
			fprintf(stdout, " (\n");
			translate(pTree->u.opr.op[1], pParams);
			fprintf(stdout, "\n) ");
			return;
		case AST_ATOMIC_GROUP:
			fprintf(stdout, "\natomic group (\n");
			translate(pTree->u.opr.op[0], pParams);
			fprintf(stdout, "\n) /*(no backtracking inside)*/ ");
			return;
		case AST_BRANCH_RESET_GROUP:
			fprintf(stdout, "\nbranch reset group (\n");
			translate(pTree->u.opr.op[0], pParams);
			fprintf(stdout, "\n) /*(alternative branches reuse the same group numbers)*/ ");
			return;
		case AST_CONDITIONAL:
			fprintf(stdout, "\nif condition (\n");
			translate(pTree->u.opr.op[0], pParams);
			fprintf(stdout, "\n) then (\n");
			translate(pTree->u.opr.op[1], pParams);
			if (pTree->u.opr.nops == 3)
			{
				fprintf(stdout, "\n) else (\n");
				translate(pTree->u.opr.op[2], pParams);
			}
			fprintf(stdout, "\n) ");
			return;
		case AST_POSITIVE_LOOKAHEAD:
			fprintf(stdout, " if and only if followed by\n(\n");
			translate(pTree->u.opr.op[0], pParams);
			fprintf(stdout, "\n)");
			return;
		case AST_NEGATIVE_LOOKAHEAD:
			fprintf(stdout, " if and only if not followed by\n(\n");
			translate(pTree->u.opr.op[0], pParams);
			fprintf(stdout, "\n)");
			return;
		case AST_POSITIVE_LOOKBEHIND:
			fprintf(stdout, " if and only if preceded by\n(\n");
			translate(pTree->u.opr.op[0], pParams);
			fprintf(stdout, "\n)");
			return;
		case AST_NEGATIVE_LOOKBEHIND:
			fprintf(stdout, " if and only if not preceded by\n(\n");
			translate(pTree->u.opr.op[0], pParams);
			fprintf(stdout, "\n)");
			return;
		case AST_POSITIVE_SET:
			fprintf(stdout, "a character in set [");
			pParams->bInSet = 1;
			translate(pTree->u.opr.op[0], pParams);
			pParams->bInSet = 0;
			fprintf(stdout, "] ");
			return;
		case AST_NEGATIVE_SET:
			fprintf(stdout, "a character not in set [");
			pParams->bInSet = 1;
			translate(pTree->u.opr.op[0], pParams);
			pParams->bInSet = 0;
			fprintf(stdout, "] ");
			return;
		case AST_RANGE:
			fprintf(stdout, "a character between ");
			translate(pTree->u.opr.op[0], pParams);
			fprintf(stdout, " and ");
			translate(pTree->u.opr.op[1], pParams);
			/* fprintf(stdout, "]"); */
			return;
		case AST_SET_ITEMS:
			translate(pTree->u.opr.op[0], pParams);
			fprintf(stdout, ", ");
			translate(pTree->u.opr.op[1], pParams);
			return;
		}
	}
	}
}

char *prescan(char const *s, char const *szExeName)
{
	char *retString = NULL;
	int len;
	int n = 0;

	len = strlen(s);
	if (len <= 0)
	{
		fprintf(stderr, "Usage: %s regexp\nRegexp must be a non-empty string.\n", szExeName);
		return NULL;
	}

	/*
	 * Ogni barra deve essere seguita da un carattere. Si scorre la stringa perche'
	 * "\\c\\" e' valido: la seconda barra e' l'argomento di "\\c".
	 */
	while (n < len)
	{
		if (s[n] != '\\')
		{
			n++;
			continue;
		}
		if (n + 1 >= len)
		{
			fprintf(stderr, "Error: Backslash character at end of line\n");
			return NULL;
		}
		n += (s[n + 1] == 'c' && n + 2 < len) ? 3 : 2;
	}

	retString = (char *)malloc(sizeof(char) * (len + 1));
	if (!retString)
	{
		fprintf(stderr, "Prescan error: out of memory.\n");
		return NULL;
	}
	strcpy(retString, s);

	return retString;
}

/*
 * Se l'espressione non ha alternative al livello principale, le ancore ^ iniziale
 * e $ finale valgono per tutta l'espressione: le toglie dall'albero, cosi' da
 * poterle descrivere nell'intestazione. In tutti gli altri casi restano al loro
 * posto e vengono tradotte da translate().
 */
static nodeType *extractAnchor(nodeType *pTree, int anchorType, int side, int *bFound)
{
	nodeType **ppNode = &pTree;
	nodeType *pParent;

	while ((*ppNode)->type == typeOpr && (*ppNode)->u.opr.oper == AST_CONCATENATION)
	{
		pParent = *ppNode;
		if (pParent->u.opr.op[side]->type == typeCon && pParent->u.opr.op[side]->type1 == anchorType)
		{
			/* la concatenazione viene sostituita dall'altro suo operando (l'arena libera tutto a fine main) */
			*ppNode = pParent->u.opr.op[1 - side];
			*bFound = 1;
			break;
		}
		ppNode = &(pParent->u.opr.op[side]);
	}

	return pTree;
}

static void print_header_comment(const char *pat)
{
	fprintf(stdout, "\n# The regular expression '");
	for (; *pat; pat++)
	{
		if (*pat == '\n')
			fputs("\\n", stdout);
		else if (*pat == '\r')
			fputs("\\r", stdout);
		else
			fputc(*pat, stdout);
	}
	fprintf(stdout, "' reads:\n\n");
}

static void print_cli_error(const char *szInput, const RegexError *err)
{
	int i;
	size_t mlen = strlen(err->message);
	const char *nl = (mlen > 0 && err->message[mlen - 1] == '\n') ? "" : "\n";

	fprintf(stderr, "Error at columns %d:%d -> %s%s",
			err->firstColumn, err->lastColumn, err->message, nl);
	fprintf(stderr, "%s\n", szInput);
	for (i = 0; i < err->firstColumn; i++)
		fprintf(stderr, " ");
	for (i = 0; i <= (err->lastColumn - err->firstColumn); i++)
		fprintf(stderr, "^");
	fprintf(stderr, "\n");
}

int main(int argc, char *argv[])
{
	RegexAstResult res;
	RegexError err;
	TranslateParams tParams;
	int bBegin = 0, bEnd = 0;

	if (!VLCREGEX_CHECK_ABI())
	{
		fprintf(stderr, "ERROR: incompatible libvlcregex version (header %d.%d.%d, runtime %s).\n",
				VLCREGEX_VERSION_MAJOR, VLCREGEX_VERSION_MINOR, VLCREGEX_VERSION_PATCH, vlcregex_get_version());
		return EXIT_FAILURE;
	}

	if (argc != 2)
	{
		fprintf(stderr, "Usage: %s regexp\n", argv[0]);
		return EXIT_FAILURE;
	}

	if (strcmp(argv[1], "^$") == 0)
	{
		print_header_comment(argv[1]);
		fprintf(stdout, "empty line /*(or string)*/\n\n");
		return EXIT_SUCCESS;
	}

	if (!vlcregex_parse(argv[1], strlen(argv[1]), &res, &err))
	{
		print_cli_error(argv[1], &err);
		return EXIT_FAILURE;
	}

	print_header_comment(argv[1]);

	res.root = extractAnchor(res.root, AST_ANCHOR_BEGIN, 0, &bBegin);
	res.root = extractAnchor(res.root, AST_ANCHOR_END, 1, &bEnd);

	if (bBegin && bEnd)
		fprintf(stdout, "at the start and end of the line /*(or string)*/ :\n");
	else if (bBegin)
		fprintf(stdout, "at the start of the line /*(or string)*/ :\n");
	else if (bEnd)
		fprintf(stdout, "at the end of the line /*(or string)*/ :\n");

	initTranslateParams(&tParams);
	translate(res.root, &tParams);
	fprintf(stdout, "\n");

	vlcregex_ast_free(&res);
	return EXIT_SUCCESS;
}
