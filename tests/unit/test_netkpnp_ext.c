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
// unit tests of the extensions a KPNP shell offers (Netkpnp_Extensions in qcommon/net_kpnp.c), for each combination of
// the offer flags: wide movement's always, then the movement modules', the declaring modules' and the oriented trace's,
// each only with the flags it needs
#include "acutest.h"
#include "fakes.h"
#include "../../qcommon/net_kpnp.h"
#include "../../game/kp_move_wide.h"

// the library's random port, which these tests never call
void Sys_RandomBytes (void *buffer, size_t size)
{
	memset (buffer, 0, size);
}

// the names offered with offers, in order, joined by spaces
static const char *offered (int offers)
{
	static char			text[256];
	const kpnp_ext_offer	*list;
	size_t				count, i, n = 0;

	list = Netkpnp_Extensions (offers, &count);
	text[0] = 0;
	for (i = 0; i < count; i++)
	{
		TEST_CHECK (list[i].size == sizeof(kpnp_ext_offer) && !list[i].needs_block && !list[i].bytes.n);
		n += (size_t)snprintf (text + n, sizeof(text) - n, "%s%s", i ? " " : "", list[i].name);
	}
	return text;
}

#define WIDE	KP_MOVE_WIDE_DRAFT1
#define CODE	NETKPNP_EXT_MOVECODE
#define MODES	NETKPNP_EXT_MOVEMODES
#define ORIENT	NETKPNP_EXT_MOVEORIENTED
#define PRESENT	NETKPNP_EXT_MOVEPRESENT

static void test_offers (void)
{
	const int	c = NETKPNP_OFFER_MOVECODE, m = NETKPNP_OFFER_MODES, o = NETKPNP_OFFER_ORIENTED, p = NETKPNP_OFFER_PRESENT;

	TEST_CHECK (!strcmp (offered (0), WIDE));
	TEST_CHECK (!strcmp (offered (c), WIDE " " CODE));
	TEST_CHECK (!strcmp (offered (c | m), WIDE " " CODE " " MODES));
	TEST_CHECK (!strcmp (offered (c | o), WIDE " " CODE " " ORIENT));
	TEST_CHECK (!strcmp (offered (c | m | o), WIDE " " CODE " " MODES " " ORIENT));
	TEST_CHECK (!strcmp (offered (c | p), WIDE " " CODE " " PRESENT));
	TEST_CHECK (!strcmp (offered (c | m | o | p), WIDE " " CODE " " MODES " " ORIENT " " PRESENT));
	TEST_CHECK (!strcmp (offered (m), WIDE));
	TEST_CHECK (!strcmp (offered (o), WIDE));
	TEST_CHECK (!strcmp (offered (p), WIDE));
	TEST_CHECK (!strcmp (offered (m | o | p), WIDE));
	TEST_CHECK (NETKPNP_OFFER_MOVEMENT == (c | m | o | p | NETKPNP_OFFER_SPHERE));
}

TEST_LIST = {
	{ "offers", test_offers },
	{ NULL, NULL }
};
