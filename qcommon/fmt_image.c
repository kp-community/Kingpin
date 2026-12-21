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

/*
fmt_image.c: the image decoders (PNG, JPEG, TGA, PCX, WAL) the engine and the renderer share.

PNG / JPEG decoder: stb_image v2.34 (Sean Barrett et al.), vendored unmodified as stb_image.h.
  version : 2.34 (STBI_VERSION 1)
  SHA-256 : dfc2aadda6295f67f677587773f25e5bf8c8ad427ed0db7c518525c91e72e020
  licence : MIT / public domain (dual), see the end of stb_image.h
Only the PNG and JPEG decoders are compiled, and only memory decoding. Images above 8192 in either direction are rejected
by the decoders before any allocation.
*/

#include <stdlib.h>
#include <string.h>

#include "fmt_image.h"

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_NO_STDIO
#define STBI_MAX_DIMENSIONS 8192

// stb_image is third-party code: silence its warnings here only
#if defined _MSC_VER
#pragma warning (push, 0)
#elif defined __GNUC__
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#endif
#include "stb_image.h"
#if defined _MSC_VER
#pragma warning (pop)
#elif defined __GNUC__
#pragma GCC diagnostic pop
#endif

// the largest width or height of a TGA (the PNG / JPEG decoder takes the same)
#define	TGA_MAX_DIM		8192

// a little-endian 16-bit value
static unsigned short LE16 (const unsigned char *bytes)
{
	return (unsigned short)(bytes[0] | (bytes[1] << 8));
}

/*
=============
PNG / JPEG
=============
*/

/*
A PNG file whose chunks, up to the last one, each with the length its header declares, fit inside the file. The decoder grows its image data buffer
to the length of an IDAT chunk's header before it reads the data, so a short file that declares a long chunk is refused here.
*/
static int IMG_PNGChunksFit (const unsigned char *buf, int len)
{
	static const unsigned char	signature[8] = { 0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A };
	unsigned	length;
	int			pos;

	if (len < 8 || memcmp (buf, signature, 8))
		return 1;		// not a PNG: the decoder says what it is
	for (pos = 8 ; len - pos >= 8 ; pos += 12 + (int)length)
	{
		length = (unsigned)buf[pos] << 24 | (unsigned)buf[pos + 1] << 16 | (unsigned)buf[pos + 2] << 8 | buf[pos + 3];
		if (length > (unsigned)(len - pos - 8))
			return 0;
		if (len - pos < 12 || length > (unsigned)(len - pos - 12) || !memcmp (buf + pos + 4, "IEND", 4))
			break;		// the last chunk has no room for its checksum, or is the end: the decoder stops there
	}
	return 1;
}

/*
Always 4 channels: an image without alpha comes back with alpha 255 (what the TGA decoder produces for 24-bit files).
16-bit PNG is reduced to 8 bits by the decoder; gamma chunks and colour profiles are ignored.
*/
unsigned char *IMG_DecodePNGJPEG (const unsigned char *buf, int len, int *width, int *height, const char **reason)
{
	unsigned char	*pixels;
	int				channels;

	if (reason)
		*reason = NULL;
	if (!buf || len < 8)
	{
		if (reason)
			*reason = "file too short";
		return NULL;
	}
	if (!IMG_PNGChunksFit (buf, len))
	{
		if (reason)
			*reason = "a chunk is longer than the file";
		return NULL;
	}
	pixels = stbi_load_from_memory (buf, len, width, height, &channels, 4);
	if (!pixels && reason)
		*reason = stbi_failure_reason ();
	return pixels;
}

/*
=============
TGA
=============
*/

typedef struct {
	unsigned char 	id_length, colormap_type, image_type;
	unsigned short	colormap_index, colormap_length;
	unsigned char	colormap_size;
	unsigned short	x_origin, y_origin, width, height;
	unsigned char	pixel_size, attributes;
} tgaheader_t;

// one pixel from B, G, R (, A) source order to R, G, B, A; returns the next source pixel
static const unsigned char *TGA_Pixel (const unsigned char *src, int pixelbits, unsigned char *rgba)
{
	rgba[0] = src[2];
	rgba[1] = src[1];
	rgba[2] = src[0];
	if (pixelbits == 32)
	{
		rgba[3] = src[3];
		return src + 4;
	}
	rgba[3] = 255;
	return src + 3;
}

// reads the 18-byte header of the TGA file in filedata: IMG_TGA_OK for a type IMG_DecodeTGA decodes, else what is wrong with it
// (*info: the image type of IMG_TGA_BAD_TYPE)
static int TGA_Header (const unsigned char *filedata, int filelen, tgaheader_t *header, unsigned *info)
{
	if (filelen < 18)
		return IMG_TGA_SHORT;

	header->id_length = filedata[0];
	header->colormap_type = filedata[1];
	header->image_type = filedata[2];
	header->colormap_index = LE16 (filedata + 3);
	header->colormap_length = LE16 (filedata + 5);
	header->colormap_size = filedata[7];
	header->x_origin = LE16 (filedata + 8);
	header->y_origin = LE16 (filedata + 10);
	header->width = LE16 (filedata + 12);
	header->height = LE16 (filedata + 14);
	header->pixel_size = filedata[16];
	header->attributes = filedata[17];

	if (header->image_type != 2 && header->image_type != 10)
	{
		*info = header->image_type;
		return IMG_TGA_BAD_TYPE;
	}
	if (header->colormap_type != 0 || (header->pixel_size != 32 && header->pixel_size != 24))
		return IMG_TGA_BAD_FORMAT;
	if (!header->width || !header->height || header->width > TGA_MAX_DIM || header->height > TGA_MAX_DIM)
		return IMG_TGA_BAD_SIZE;
	return IMG_TGA_OK;
}

int IMG_CheckTGA (const unsigned char *buf, int len, int *width, int *height, unsigned *info)
{
	tgaheader_t	header;
	int			status;

	*width = *height = 0;
	status = TGA_Header (buf, len, &header, info);
	if (status == IMG_TGA_OK || status == IMG_TGA_BAD_SIZE)
	{
		*width = header.width;
		*height = header.height;
	}
	return status;
}

/*
Decodes the TGA file in filedata (type 2 or 10, 24 or 32 bits) into *pixels, malloc'ed RGBA, top row first. The pixels are
allocated once the file is known to hold them (an image of run-length packets: to hold as many packets as its size needs, at
most 128 pixels each). A file that ends early gives no pixels.
*/
int IMG_DecodeTGA (const unsigned char *filedata, int filelen, unsigned char **pic, int *width, int *height, unsigned *info)
{
	tgaheader_t			header;
	unsigned char		*pixels, *dest;
	const unsigned char	*src, *end;
	int					status, columns, rows, row, column, packetcount, packetpixel, pixelbytes;
	size_t				size;
	unsigned char		runcolor[4];

	*pic = NULL;
	*width = *height = 0;
	status = TGA_Header (filedata, filelen, &header, info);
	if (status == IMG_TGA_BAD_SIZE)
	{
		*width = header.width;
		*height = header.height;
	}
	if (status != IMG_TGA_OK)
		return status;
	src = filedata + 18;
	end = filedata + filelen;

	columns = header.width;
	rows = header.height;
	*width = columns;
	*height = rows;
	pixelbytes = header.pixel_size / 8;
	size = (size_t)columns * rows * 4;

	// the image id field, then the pixels, which the file must hold
	if (header.id_length > end - src)
		src = end;
	else
		src += header.id_length;
	if (header.image_type == 2
		? (long long)(end - src) < (long long)pixelbytes * columns * rows
		: (long long)columns * rows > (long long)(end - src) * 32)
		return IMG_TGA_SHORT;

	pixels = malloc (size);
	if (!pixels)
	{
		*info = (unsigned)size;
		return IMG_TGA_NOMEM;
	}
	*pic = pixels;

	if (header.image_type == 2)
	{
		// rows are stored bottom-up
		for (row = rows - 1 ; row >= 0 ; row--)
		{
			dest = pixels + (size_t)row * columns * 4;
			for (column = 0 ; column < columns ; column++, dest += 4)
				src = TGA_Pixel (src, header.pixel_size, dest);
		}
		return IMG_TGA_OK;
	}

	// run-length packets; a packet may continue on the next row up
	for (row = rows - 1 ; row >= 0 ; row--)
	{
		dest = pixels + (size_t)row * columns * 4;
		for (column = 0 ; column < columns ; )
		{
			int		packetheader, isrun;

			if (src >= end)
				goto truncated;
			packetheader = *src++;
			isrun = packetheader & 0x80;

			packetcount = 1 + (packetheader & 0x7f);
			if (isrun)
			{
				if (end - src < pixelbytes)
					goto truncated;
				src = TGA_Pixel (src, header.pixel_size, runcolor);
			}
			for (packetpixel = 0 ; packetpixel < packetcount ; packetpixel++)
			{
				if (isrun)
					memcpy (dest, runcolor, 4);
				else
				{
					if (end - src < pixelbytes)
						goto truncated;
					src = TGA_Pixel (src, header.pixel_size, dest);
				}
				dest += 4;
				if (++column == columns)
				{
					column = 0;
					if (row == 0)
						return IMG_TGA_OK;
					row--;
					dest = pixels + (size_t)row * columns * 4;
				}
			}
		}
	}
	return IMG_TGA_OK;

truncated:
	free (pixels);
	*pic = NULL;
	return IMG_TGA_SHORT;
}

/*
=============
PCX
=============
*/

// where the packed rows start, and the size of the palette that ends the file
#define	PCX_DATA_OFFSET		128
#define	PCX_PALETTE_SIZE	768

int IMG_DecodePCX (const unsigned char *filedata, int filelen, unsigned char **pic, unsigned char **palette, int *width, int *height)
{
	unsigned char		*pixels, *rowstart;
	const unsigned char	*packed, *end;
	int					column, row, columns, rows, databyte, runlength;

	*pic = NULL;
	*palette = NULL;

	// the header (little-endian xmax at 8, ymax at 10), the palette in the last 768 bytes, and the packed rows between them
	if (filelen < PCX_DATA_OFFSET + PCX_PALETTE_SIZE
		|| filedata[0] != 0x0a || filedata[1] != 5 || filedata[2] != 1 || filedata[3] != 8
		|| LE16 (filedata + 8) >= 640 || LE16 (filedata + 10) >= 480)
		return IMG_PCX_BAD_HEADER;

	columns = LE16 (filedata + 8) + 1;
	rows = LE16 (filedata + 10) + 1;
	*width = columns;
	*height = rows;
	pixels = malloc (columns * rows);
	*palette = malloc (PCX_PALETTE_SIZE);
	if (!pixels || !*palette)
	{
		free (pixels);
		free (*palette);
		*palette = NULL;
		return IMG_PCX_NOMEM;
	}
	memcpy (*palette, filedata + filelen - PCX_PALETTE_SIZE, PCX_PALETTE_SIZE);

	// run-length decode: a byte with both top bits set gives a count (low 6 bits) for the byte that follows; a run
	// goes no further than the end of its row
	packed = filedata + PCX_DATA_OFFSET;
	end = filedata + filelen - PCX_PALETTE_SIZE;
	for (row = 0, rowstart = pixels ; row < rows ; row++, rowstart += columns)
	{
		for (column = 0 ; column < columns ; )
		{
			if (packed >= end)
				goto malformed;
			databyte = *packed++;
			if ((databyte & 0xC0) == 0xC0)
			{
				runlength = databyte & 0x3F;
				if (packed >= end)
					goto malformed;
				databyte = *packed++;
			}
			else
				runlength = 1;
			while (runlength-- > 0 && column < columns)
				rowstart[column++] = databyte;
		}
	}

	*pic = pixels;
	return IMG_PCX_OK;

malformed:
	free (pixels);
	free (*palette);
	*palette = NULL;
	return IMG_PCX_MALFORMED;
}

/*
=============
WAL
=============
*/

// a little-endian 32-bit value
static int WAL_Long (const unsigned char *bytes)
{
	return (int)((unsigned)bytes[0] | (unsigned)bytes[1] << 8 | (unsigned)bytes[2] << 16 | (unsigned)bytes[3] << 24);
}

int IMG_CheckWAL (const unsigned char *buf, int len, int *width, int *height, int *offset)
{
	// the header (the name, then the width, the height and the offset of each mip level), and the first mip level inside the file
	if (len >= 100)
	{
		*width = WAL_Long (buf + 32);
		*height = WAL_Long (buf + 36);
		*offset = WAL_Long (buf + 40);
	}
	else
		*width = *height = *offset = 0;
	return !(*width < 1 || *height < 1 || *offset < 0 || *offset > len || (long long)*width * *height > len - *offset);
}
