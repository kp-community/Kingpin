/*
Copyright (C) 2026 The Community Kingpin contributors

This program is free software; you can redistribute it and/or
modify it under the terms of the GNU General Public License
as published by the Free Software Foundation; either version 2
of the License, or (at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.

See the GNU General Public License for more details.
*/
// movecode_check.c: the check of a movement module's bytes and the path its file is stored under (movecode.h); no runtime
//
// The check enforces kpmovecode.h's rules on the module's shape; of the code it reads only each function's locals, and leaves
// the instructions to the runtime, which validates them when it loads the module. Every count and size is read with a
// bounded reader and checked against the bytes left before use. The declaration's export (KPM_EXPORT_DECL_OFFSET) is
// optional; when the module has it, it is checked as KPM_EXPORT_IO_OFFSET is, and the declaration itself is the bridge's
// to read and check when it opens the module.
#include "qcommon.h"
#include "movecode.h"
#include "kpmovecode.h"

#define WASM_HEADER_BYTES	8
#define WASM_SECTIONS		12		// the section ids of WebAssembly 1.0: 0 (custom) to 11 (data)
#define WASM_NAME_BYTES		32		// of a name from the file, at most, quoted in a reason
#define WASM_NONE			UINT32_MAX

// the sections whose contents the check reads
enum { SEC_CUSTOM, SEC_TYPE, SEC_IMPORT, SEC_FUNCTION, SEC_TABLE, SEC_MEMORY, SEC_GLOBAL, SEC_EXPORT, SEC_START, SEC_ELEMENT,
	SEC_CODE };

// value types, and the kinds of an import or export
#define WASM_I32		0x7F
#define WASM_I64		0x7E
#define WASM_F32		0x7D
#define WASM_F64		0x7C
#define WASM_FUNCTYPE	0x60
#define WASM_FUNCREF	0x70
#define KIND_FUNCTION	0
#define KIND_MEMORY		2
#define KIND_GLOBAL		3

// the host calls a module may import, with their types (kpmovecode.h)
static const struct
{
	const char	*name;
	byte		params[14];
	int			numparams;
	byte		result;			// 0: none
} wasm_hostcalls[] = {
	{ KPM_IMPORT_TRACE, { WASM_F32, WASM_F32, WASM_F32, WASM_F32, WASM_F32, WASM_F32, WASM_F32, WASM_F32, WASM_F32,
		WASM_F32, WASM_F32, WASM_F32, WASM_I32, WASM_I32 }, 14, 0 },
	{ KPM_IMPORT_POINTCONTENTS, { WASM_F32, WASM_F32, WASM_F32 }, 3, WASM_I32 },
	{ KPM_IMPORT_TRACE_ORIENTED, { WASM_I32, WASM_I32 }, 2, 0 },
};

#define WASM_HOSTCALLS	((int)(sizeof (wasm_hostcalls) / sizeof (wasm_hostcalls[0])))

// a span of the file, read from the front
typedef struct
{
	const byte	*p, *end;
} wreader_t;

typedef struct
{
	wreader_t	section[WASM_SECTIONS];	// each section's contents; p NULL: not in the file
	uint32_t	numtypes;
	uint32_t	numimports;				// function imports (the only kind allowed)
	qboolean	imported[WASM_HOSTCALLS];	// each host call, once imported
	uint32_t	numfunctions;			// imported and defined
	uint32_t	mutableglobal;			// the one mutable global, or WASM_NONE
	byte		mutabletype;
	uint32_t	stackglobal;			// the global exported as KPM_EXPORT_STACK_POINTER, or WASM_NONE
	uint32_t	iofunction;				// the functions exported as KPM_EXPORT_IO_OFFSET, KPM_EXPORT_MOVE and
	uint32_t	movefunction;			// KPM_EXPORT_DECL_OFFSET, or WASM_NONE
	uint32_t	declfunction;
	qboolean	memoryexported;
	char		*why;
	int			whysize;
} wcheck_t;

/*
==============================================================================

THE BOUNDED READER

==============================================================================
*/

static qboolean W_Byte (wreader_t *r, byte *v)
{
	if (r->p >= r->end)
		return false;
	*v = *r->p++;
	return true;
}

// an unsigned LEB128 value of at most 32 bits
static qboolean W_U32 (wreader_t *r, uint32_t *v)
{
	uint32_t	x = 0;
	byte		b;
	int			i;

	for (i = 0 ; i < 5 ; i++)
	{
		if (!W_Byte (r, &b))
			return false;
		if (i == 4 && (b & 0xF0))
			return false;			// more than 32 bits
		x |= (uint32_t)(b & 0x7F) << (7 * i);
		if (!(b & 0x80))
		{
			*v = x;
			return true;
		}
	}
	return false;
}

// the next n bytes as a span of their own
static qboolean W_Span (wreader_t *r, uint32_t n, wreader_t *span)
{
	if ((uint64_t)n > (uint64_t)(r->end - r->p))
		return false;
	span->p = r->p;
	span->end = r->p + n;
	r->p += n;
	return true;
}

// a count of entries that take at least one byte each, so a count larger than the bytes left is refused at once
static qboolean W_Count (wreader_t *r, uint32_t *n)
{
	return W_U32 (r, n) && (uint64_t)*n <= (uint64_t)(r->end - r->p);
}

// a vector of bytes: a name, or a list of value types
static qboolean W_Vector (wreader_t *r, wreader_t *v)
{
	uint32_t	n;

	return W_U32 (r, &n) && W_Span (r, n, v);
}

// a signed LEB128 value of at most maxbytes bytes, skipped
static qboolean W_SkipSigned (wreader_t *r, int maxbytes)
{
	byte	b;
	int		i;

	for (i = 0 ; i < maxbytes ; i++)
	{
		if (!W_Byte (r, &b))
			return false;
		if (!(b & 0x80))
			return true;
	}
	return false;
}

// a global's initial value: one constant or global.get, then end
static qboolean W_SkipConstExpr (wreader_t *r)
{
	wreader_t	skip;
	uint32_t	index;
	byte		op, end;

	if (!W_Byte (r, &op))
		return false;
	switch (op)
	{
	case 0x41:	// i32.const
		if (!W_SkipSigned (r, 5))
			return false;
		break;
	case 0x42:	// i64.const
		if (!W_SkipSigned (r, 10))
			return false;
		break;
	case 0x43:	// f32.const
		if (!W_Span (r, 4, &skip))
			return false;
		break;
	case 0x44:	// f64.const
		if (!W_Span (r, 8, &skip))
			return false;
		break;
	case 0x23:	// global.get
		if (!W_U32 (r, &index))
			return false;
		break;
	default:
		return false;
	}
	return W_Byte (r, &end) && end == 0x0B;
}

static qboolean W_IsValueType (byte t)
{
	return t == WASM_I32 || t == WASM_I64 || t == WASM_F32 || t == WASM_F64;
}

static qboolean W_Fail (wcheck_t *c, const char *fmt, ...) KP_PRINTF (2, 3);

static qboolean W_Fail (wcheck_t *c, const char *fmt, ...)
{
	va_list		args;

	va_start (args, fmt);
	vsnprintf (c->why, c->whysize, fmt, args);
	va_end (args);
	return false;
}

// a name from the file, for a reason: at most WASM_NAME_BYTES of its bytes, each outside printable ASCII as '?'
static const char *W_Quote (const wreader_t *name, char out[WASM_NAME_BYTES + 1])
{
	int		i;

	for (i = 0 ; i < WASM_NAME_BYTES && name->p + i < name->end ; i++)
		out[i] = name->p[i] >= 0x20 && name->p[i] < 0x7F ? (char)name->p[i] : '?';
	out[i] = 0;
	return out;
}

static qboolean W_NameIs (const wreader_t *name, const char *s)
{
	size_t	n = strlen (s);

	return (size_t)(name->end - name->p) == n && !memcmp (name->p, s, n);
}

/*
==============================================================================

THE TYPES

==============================================================================
*/

// the parameter and result types of type index (index < c->numtypes)
static qboolean W_FuncType (const wcheck_t *c, uint32_t index, wreader_t *params, wreader_t *results)
{
	wreader_t	r = c->section[SEC_TYPE];
	uint32_t	n, i;
	byte		form;

	if (!W_U32 (&r, &n))
		return false;
	for (i = 0 ; i <= index ; i++)
		if (!W_Byte (&r, &form) || !W_Vector (&r, params) || !W_Vector (&r, results))
			return false;
	return true;
}

static qboolean W_TypeIs (const wcheck_t *c, uint32_t index, const byte *params, int numparams, byte result)
{
	wreader_t	p, r;

	if (!W_FuncType (c, index, &p, &r) || p.end - p.p != numparams || (numparams && memcmp (p.p, params, numparams)))
		return false;
	return result ? r.end - r.p == 1 && r.p[0] == result : r.end == r.p;
}

static qboolean W_CheckTypes (wcheck_t *c)
{
	wreader_t	r = c->section[SEC_TYPE], params, results;
	uint32_t	i;
	byte		form;

	if (!r.p)
		return true;
	if (!W_Count (&r, &c->numtypes))
		return W_Fail (c, "bad type count");
	for (i = 0 ; i < c->numtypes ; i++)
	{
		if (!W_Byte (&r, &form) || form != WASM_FUNCTYPE || !W_Vector (&r, &params) || !W_Vector (&r, &results))
			return W_Fail (c, "bad function type %u", i);
		if (results.end - results.p > 1)
			return W_Fail (c, "function type %u has more than one result", i);
		for ( ; params.p < params.end ; params.p++)
			if (!W_IsValueType (*params.p))
				return W_Fail (c, "function type %u has a bad parameter type", i);
		if (results.p < results.end && !W_IsValueType (*results.p))
			return W_Fail (c, "function type %u has a bad result type", i);
	}
	return r.p == r.end || W_Fail (c, "the type section is longer than its types");
}

/*
==============================================================================

IMPORTS, FUNCTIONS, MEMORY, GLOBALS AND EXPORTS

==============================================================================
*/

// one import: one of the host calls, with its type, at most once
static qboolean W_CheckImport (wcheck_t *c, wreader_t *r)
{
	char		qm[WASM_NAME_BYTES + 1], qf[WASM_NAME_BYTES + 1];
	wreader_t	module, field;
	uint32_t	type;
	byte		kind;
	int			call;

	if (!W_Vector (r, &module) || !W_Vector (r, &field) || !W_Byte (r, &kind))
		return W_Fail (c, "bad import");
	if (kind != KIND_FUNCTION)
		return W_Fail (c, "import %s.%s is not a function", W_Quote (&module, qm), W_Quote (&field, qf));
	for (call = 0 ; call < WASM_HOSTCALLS ; call++)
		if (W_NameIs (&module, KPM_IMPORT_MODULE) && W_NameIs (&field, wasm_hostcalls[call].name))
			break;
	if (call == WASM_HOSTCALLS)
		return W_Fail (c, "import %s.%s is not a movement host call", W_Quote (&module, qm), W_Quote (&field, qf));
	if (!W_U32 (r, &type) || type >= c->numtypes)
		return W_Fail (c, "import %s with a bad type index", wasm_hostcalls[call].name);
	if (!W_TypeIs (c, type, wasm_hostcalls[call].params, wasm_hostcalls[call].numparams, wasm_hostcalls[call].result))
		return W_Fail (c, "import %s has the wrong type", wasm_hostcalls[call].name);
	if (c->imported[call])
		return W_Fail (c, "import %s twice", wasm_hostcalls[call].name);
	c->imported[call] = true;
	c->numimports++;
	return true;
}

static qboolean W_CheckImports (wcheck_t *c)
{
	wreader_t	r = c->section[SEC_IMPORT];
	uint32_t	n, i;

	if (!r.p)
		return true;
	if (!W_Count (&r, &n))
		return W_Fail (c, "bad import count");
	for (i = 0 ; i < n ; i++)
		if (!W_CheckImport (c, &r))
			return false;
	return r.p == r.end || W_Fail (c, "the import section is longer than its imports");
}

static qboolean W_CheckFunctions (wcheck_t *c)
{
	wreader_t	r = c->section[SEC_FUNCTION];
	uint32_t	n, i, type;

	c->numfunctions = c->numimports;
	if (!r.p)
		return true;
	if (!W_Count (&r, &n))
		return W_Fail (c, "bad function count");
	for (i = 0 ; i < n ; i++)
		if (!W_U32 (&r, &type) || type >= c->numtypes)
			return W_Fail (c, "function %u has a bad type index", c->numimports + i);
	c->numfunctions += n;
	return r.p == r.end || W_Fail (c, "the function section is longer than its functions");
}

// the type index of a defined function (numimports <= index < numfunctions)
static uint32_t W_FunctionType (const wcheck_t *c, uint32_t index)
{
	wreader_t	r = c->section[SEC_FUNCTION];
	uint32_t	n, i, type = WASM_NONE;

	if (!W_U32 (&r, &n))
		return WASM_NONE;
	for (i = c->numimports ; i <= index ; i++)
		if (!W_U32 (&r, &type))
			return WASM_NONE;
	return type;
}

// limits: a flags byte, a minimum and, when bit 0 of the flags is set, a maximum (else *max is UINT32_MAX)
static qboolean W_Limits (wreader_t *r, byte *flags, uint32_t *min, uint32_t *max)
{
	*max = UINT32_MAX;
	return W_Byte (r, flags) && W_U32 (r, min) && (!(*flags & 1) || W_U32 (r, max));
}

// the module's own table, if it has one (WebAssembly 1.0 allows one), of at most KPM_MAX_TABLE entries
static qboolean W_CheckTable (wcheck_t *c)
{
	wreader_t	r = c->section[SEC_TABLE];
	uint32_t	n, min, max;
	byte		type, flags;

	if (!r.p)
		return true;
	if (!W_U32 (&r, &n))
		return W_Fail (c, "bad table count");
	if (n > 1)
		return W_Fail (c, "more than one table");
	if (n == 0)
		return r.p == r.end || W_Fail (c, "the table section is longer than its tables");
	if (!W_Byte (&r, &type) || type != WASM_FUNCREF || !W_Limits (&r, &flags, &min, &max) || flags > 1)
		return W_Fail (c, "bad table");
	if (min > KPM_MAX_TABLE)
		return W_Fail (c, "a table of %u entries, over the limit of %d", min, KPM_MAX_TABLE);
	if (max < min)
		return W_Fail (c, "the table's maximum of %u entries is under its minimum of %u", max, min);
	return r.p == r.end || W_Fail (c, "the table section is longer than its tables");
}

// exactly one memory, its minimum equal to its maximum, at most KPM_MAX_PAGES pages
static qboolean W_CheckMemory (wcheck_t *c)
{
	wreader_t	r = c->section[SEC_MEMORY];
	uint32_t	n, min, max;
	byte		flags;

	if (!r.p)
		return W_Fail (c, "no memory");
	if (!W_U32 (&r, &n))
		return W_Fail (c, "bad memory count");
	if (n == 0)
		return W_Fail (c, "no memory");
	if (n != 1)
		return W_Fail (c, "%u memories: a module has exactly one", n);
	if (!W_Limits (&r, &flags, &min, &max))
		return W_Fail (c, "bad memory limits");
	if (flags == 0)
		return W_Fail (c, "the memory has no maximum (its minimum must equal its maximum)");
	if (flags != 1)
		return W_Fail (c, "bad memory limits");
	if (min != max)
		return W_Fail (c, "the memory's minimum of %u pages is not its maximum of %u", min, max);
	if (max == 0 || max > KPM_MAX_PAGES)
		return W_Fail (c, "a memory of %u pages (1 to %d)", max, KPM_MAX_PAGES);
	return r.p == r.end || W_Fail (c, "the memory section is longer than its memory");
}

// at most one mutable global (W_CheckExports checks it is the stack pointer)
static qboolean W_CheckGlobals (wcheck_t *c)
{
	wreader_t	r = c->section[SEC_GLOBAL];
	uint32_t	n, i;
	byte		type, mut;

	if (!r.p)
		return true;
	if (!W_Count (&r, &n))
		return W_Fail (c, "bad global count");
	for (i = 0 ; i < n ; i++)
	{
		if (!W_Byte (&r, &type) || !W_IsValueType (type) || !W_Byte (&r, &mut) || mut > 1 || !W_SkipConstExpr (&r))
			return W_Fail (c, "bad global %u", i);
		if (!mut)
			continue;
		if (c->mutableglobal != WASM_NONE)
			return W_Fail (c, "globals %u and %u are mutable: only %s may be", c->mutableglobal, i, KPM_EXPORT_STACK_POINTER);
		c->mutableglobal = i;
		c->mutabletype = type;
	}
	return r.p == r.end || W_Fail (c, "the global section is longer than its globals");
}

// one export: one of the five names kpmovecode.h gives (KPM_EXPORT_DECL_OFFSET and KPM_EXPORT_STACK_POINTER optional), of
// its kind
static qboolean W_CheckExport (wcheck_t *c, wreader_t *r)
{
	char		q[WASM_NAME_BYTES + 1];
	wreader_t	name;
	uint32_t	index;
	byte		kind;

	if (!W_Vector (r, &name) || !W_Byte (r, &kind) || kind > KIND_GLOBAL || !W_U32 (r, &index))
		return W_Fail (c, "bad export");
	if (W_NameIs (&name, KPM_EXPORT_MEMORY) && kind == KIND_MEMORY)
		c->memoryexported = true;
	else if (W_NameIs (&name, KPM_EXPORT_IO_OFFSET) && kind == KIND_FUNCTION)
		c->iofunction = index;
	else if (W_NameIs (&name, KPM_EXPORT_MOVE) && kind == KIND_FUNCTION)
		c->movefunction = index;
	else if (W_NameIs (&name, KPM_EXPORT_DECL_OFFSET) && kind == KIND_FUNCTION)
		c->declfunction = index;
	else if (W_NameIs (&name, KPM_EXPORT_STACK_POINTER) && kind == KIND_GLOBAL)
		c->stackglobal = index;
	else
		return W_Fail (c, "export %s (kind %d) is not one a movement module has", W_Quote (&name, q), kind);
	return true;
}

// an exported function the engine calls: defined by the module (not a host call), of the type given
static qboolean W_CheckExportType (wcheck_t *c, const char *name, uint32_t index, byte result, const char *type)
{
	if (index == WASM_NONE)
		return W_Fail (c, "no export %s %s", name, type);
	if (index < c->numimports || index >= c->numfunctions || !W_TypeIs (c, W_FunctionType (c, index), NULL, 0, result))
		return W_Fail (c, "export %s is not a function %s", name, type);
	return true;
}

static qboolean W_CheckExports (wcheck_t *c)
{
	wreader_t	r = c->section[SEC_EXPORT];
	uint32_t	n, i;

	if (r.p)
	{
		if (!W_Count (&r, &n))
			return W_Fail (c, "bad export count");
		for (i = 0 ; i < n ; i++)
			if (!W_CheckExport (c, &r))
				return false;
		if (r.p != r.end)
			return W_Fail (c, "the export section is longer than its exports");
	}
	if (!c->memoryexported)
		return W_Fail (c, "no export %s", KPM_EXPORT_MEMORY);
	if (!W_CheckExportType (c, KPM_EXPORT_IO_OFFSET, c->iofunction, WASM_I32, "() -> i32")
		|| !W_CheckExportType (c, KPM_EXPORT_MOVE, c->movefunction, 0, "() -> ()")
		|| (c->declfunction != WASM_NONE
		&& !W_CheckExportType (c, KPM_EXPORT_DECL_OFFSET, c->declfunction, WASM_I32, "() -> i32")))
		return false;
	if (c->mutableglobal != WASM_NONE && (c->mutableglobal != c->stackglobal || c->mutabletype != WASM_I32))
		return W_Fail (c, "global %u is mutable: only an exported i32 %s may be", c->mutableglobal, KPM_EXPORT_STACK_POINTER);
	return true;
}

// the locals each function body declares, at most KPM_MAX_LOCALS a function: the runtime sizes a function's record from
// their count before it validates the code
static qboolean W_CheckLocals (wcheck_t *c)
{
	wreader_t	r = c->section[SEC_CODE], body;
	uint32_t	n, i, entries, j, count;
	uint64_t	total;
	byte		type;

	if (!r.p)
		return true;
	if (!W_Count (&r, &n))
		return W_Fail (c, "bad code count");
	for (i = 0 ; i < n ; i++)
	{
		if (!W_Vector (&r, &body) || !W_Count (&body, &entries))
			return W_Fail (c, "bad body of function %u", c->numimports + i);
		for (total = 0, j = 0 ; j < entries ; j++)
		{
			if (!W_U32 (&body, &count) || !W_Byte (&body, &type))
				return W_Fail (c, "bad locals of function %u", c->numimports + i);
			total += count;
			if (total > KPM_MAX_LOCALS)
				return W_Fail (c, "function %u has more than %d locals", c->numimports + i, KPM_MAX_LOCALS);
		}
	}
	return true;
}

/*
==============================================================================

THE FILE

==============================================================================
*/

// the sections, in order, each inside the file; custom sections are skipped
static qboolean W_CheckSections (wcheck_t *c, wreader_t *file)
{
	wreader_t	contents;
	uint32_t	size;
	byte		id, last = 0;

	while (file->p < file->end)
	{
		if (!W_Byte (file, &id) || !W_U32 (file, &size) || !W_Span (file, size, &contents))
			return W_Fail (c, "a section runs past the end of the file");
		if (id == SEC_CUSTOM)
			continue;
		if (id >= WASM_SECTIONS)
			return W_Fail (c, "section %d is not a WebAssembly 1.0 section", id);
		if (id <= last)
			return W_Fail (c, "section %d is out of order or repeated", id);
		if (id == SEC_START)
			return W_Fail (c, "a start function (no code may run when the module loads)");
		c->section[id] = contents;
		last = id;
	}
	return true;
}

// the whole check of data (length bytes) into c, which it clears first
static qboolean W_Check (wcheck_t *c, const byte *data, int length, char *why, int whysize)
{
	static const byte	header[WASM_HEADER_BYTES] = { 0, 'a', 's', 'm', 1, 0, 0, 0 };
	wreader_t			file;

	memset (c, 0, sizeof(*c));
	c->why = why;
	c->whysize = whysize;
	c->mutableglobal = c->stackglobal = c->iofunction = c->movefunction = c->declfunction = WASM_NONE;
	if (length > KPM_MAX_FILE)
		return W_Fail (c, "%d bytes, over the limit of %d", length, KPM_MAX_FILE);
	if (!data || length < WASM_HEADER_BYTES || memcmp (data, header, WASM_HEADER_BYTES))
		return W_Fail (c, "not a WebAssembly 1.0 module");
	file.p = data + WASM_HEADER_BYTES;
	file.end = data + length;
	return W_CheckSections (c, &file) && W_CheckTypes (c) && W_CheckImports (c) && W_CheckFunctions (c)
		&& W_CheckTable (c) && W_CheckMemory (c) && W_CheckGlobals (c) && W_CheckExports (c) && W_CheckLocals (c);
}

/*
=================
Movecode_CheckImports
=================
*/
qboolean Movecode_CheckImports (const byte *data, int length, int *imports, char *why, int whysize)
{
	wcheck_t	c;
	int			call;

	*imports = 0;
	if (!W_Check (&c, data, length, why, whysize))
		return false;
	for (call = 0 ; call < WASM_HOSTCALLS ; call++)
		if (c.imported[call])
			*imports |= 1 << call;
	return true;
}

/*
=================
Movecode_Check
=================
*/
qboolean Movecode_Check (const byte *data, int length, char *why, int whysize)
{
	int		imports;

	return Movecode_CheckImports (data, length, &imports, why, whysize);
}

/*
=================
Movecode_ImportBit
=================
*/
int Movecode_ImportBit (const char *name)
{
	int		call;

	for (call = 0 ; call < WASM_HOSTCALLS ; call++)
		if (!strcmp (name, wasm_hostcalls[call].name))
			return 1 << call;
	return 0;
}

void Movecode_StorePath (const byte hash[SHA256_BYTES], char *path, int size)
{
	char	hex[SHA256_HEX];

	SHA256_DigestHex (hash, hex);
	snprintf (path, size, "kpmove/%.*s.wasm", MOVECODE_STORE_ID * 2, hex);
}
