#ifndef __ASM_ASM_BUG_H
/*
 * Copyright (C) 2017  ARM Limited
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 as
 * published by the Free Software Foundation.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */
#define __ASM_ASM_BUG_H

#include <asm/brk-imm.h>

#ifdef CONFIG_DEBUG_BUGVERBOSE
#define _BUGVERBOSE_LOCATION(file, line) __BUGVERBOSE_LOCATION(file, line)
#define __BUGVERBOSE_LOCATION(file, line)			\
		.pushsection .rodata.str,"aMS",@progbits,1;	\
	14472:	.string file;					\
		.popsection;					\
								\
		.long 14472b - 14470b;				\
		.short line;
#else
#define _BUGVERBOSE_LOCATION(file, line)
#endif

#ifdef CONFIG_GENERIC_BUG
#define __BUG_ENTRY_START				\
		.pushsection __bug_table,"aw";		\
		.align 2;				\
	14470:	.long 14471f - 14470b;			\

#define __BUG_ENTRY_END					\
		.align 2;				\
		.popsection;				\
	14471:

#define __BUG_ENTRY(flags)				\
		__BUG_ENTRY_START			\
_BUGVERBOSE_LOCATION(__FILE__, __LINE__)		\
		.short flags;				\
		__BUG_ENTRY_END
#else
#define __BUG_ENTRY(flags)
#endif

#define ASM_BUG_FLAGS(flags)				\
	__BUG_ENTRY(flags)				\
	brk	BUG_BRK_IMM

#define ASM_BUG()	ASM_BUG_FLAGS(0)

/*
 * 4.19: struct bug_entry displacements are relative to the start of the
 * entry (label 14470, see lib/bug.c), not to the field itself as after
 * 69505e3d9a39 (v5.19), so the file displacement is "file - 14470b" here.
 */
#ifdef CONFIG_DEBUG_BUGVERBOSE
#define __BUG_LOCATION_STRING(file, line)		\
		".long " file "- 14470b;"		\
		".short " line ";"
#else
#define __BUG_LOCATION_STRING(file, line)
#endif

#define __BUG_ENTRY_STRING(file, line, flags)		\
		__stringify(__BUG_ENTRY_START)		\
		__BUG_LOCATION_STRING(file, line)	\
		".short " flags ";"			\
		__stringify(__BUG_ENTRY_END)

#define ARCH_WARN_ASM(file, line, flags, size)		\
	__BUG_ENTRY_STRING(file, line, flags)		\
	__stringify(brk BUG_BRK_IMM)

#define ARCH_WARN_REACHABLE

#endif /* __ASM_ASM_BUG_H */
