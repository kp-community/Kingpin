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
// the offer flags: wide movement's always, then the movement modules', the declaring modules', the oriented trace's and
// the sphere trace's, each only with the flags it needs
#include "acutest.h"
#include "fakes.h"
#include "../../qcommon/net_kpnp.h"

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

#define WIDE	NETKPNP_EXT_MOVE_WIDE
#define CODE	NETKPNP_EXT_MOVECODE
#define MODES	NETKPNP_EXT_MOVE_MODES
#define ORIENT	NETKPNP_EXT_MOVE_ORIENTED
#define SPHERE	NETKPNP_EXT_MOVE_SPHERE
#define PRESENT	NETKPNP_EXT_MOVE_PRESENT

// every combination of the five flags: the names in the order of the flags, each flag's only with the movement modules'
static void test_offers (void)
{
	const int	flags[5] = { NETKPNP_OFFER_MOVECODE, NETKPNP_OFFER_MOVE_MODES, NETKPNP_OFFER_MOVE_ORIENTED,
					NETKPNP_OFFER_MOVE_SPHERE, NETKPNP_OFFER_MOVE_PRESENT };
	const char	*const names[5] = { CODE, MODES, ORIENT, SPHERE, PRESENT };
	int			offers, i;

	for (offers = 0; offers < 32; offers++)
	{
		char	want[256] = WIDE;
		int		mask = 0;

		for (i = 0; i < 5; i++)
			mask |= (offers & (1 << i)) ? flags[i] : 0;
		if (offers & 1)
			for (i = 0; i < 5; i++)
				if (offers & (1 << i))
					strcat (strcat (want, " "), names[i]);
		TEST_CHECK (!strcmp (offered (mask), want));
		TEST_MSG ("offers %d: %s, want %s", offers, offered (mask), want);
	}
	TEST_CHECK (flags[0] == 1 && flags[1] == 2 && flags[2] == 4 && flags[3] == 8 && flags[4] == 16);
	TEST_CHECK (!strcmp (offered (flags[0] | flags[3]), WIDE " " CODE " " SPHERE));
	TEST_CHECK (!strcmp (offered (flags[0] | flags[4]), WIDE " " CODE " " PRESENT));
	TEST_CHECK (!strcmp (offered (flags[1] | flags[2] | flags[3] | flags[4]), WIDE));
	TEST_CHECK (NETKPNP_OFFER_MOVE_ALL == (flags[0] | flags[1] | flags[2] | flags[3] | flags[4]));
	TEST_CHECK (!strcmp (offered (NETKPNP_OFFER_MOVE_ALL), WIDE " " CODE " " MODES " " ORIENT " " SPHERE " " PRESENT));
}

TEST_LIST = {
	{ "offers", test_offers },
	{ NULL, NULL }
};
