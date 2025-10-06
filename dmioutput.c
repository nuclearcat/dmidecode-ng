/*
 * Generic output functions
 * This file is part of the dmidecode project.
 *
 *   Copyright (C) 2020 Jean Delvare <jdelvare@suse.de>
 *
 *   This program is free software; you can redistribute it and/or modify
 *   it under the terms of the GNU General Public License as published by
 *   the Free Software Foundation; either version 2 of the License, or
 *   (at your option) any later version.
 *
 *   This program is distributed in the hope that it will be useful,
 *   but WITHOUT ANY WARRANTY; without even the implied warranty of
 *   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *   GNU General Public License for more details.
 *
 *   You should have received a copy of the GNU General Public License
 *   along with this program; if not, write to the Free Software
 *   Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307 USA
 */

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "dmioutput.h"

enum line_type
{
	LINE_ATTR,
	LINE_SUBATTR,
	LINE_LIST,
	LINE_LIST_ITEM,
	LINE_ERROR
};

struct json_line
{
	enum line_type type;
	int indent;
	char *name;
	char *value;
};

struct json_structure
{
	unsigned int handle;
	unsigned int type;
	unsigned int length;
	char *name;
	struct json_line *lines;
	size_t line_count;
	size_t line_capacity;
};

enum message_type
{
	MESSAGE_COMMENT,
	MESSAGE_INFO
};

struct json_message
{
	enum message_type type;
	char *text;
};

static int json_mode;
static struct json_structure *structures;
static size_t structure_count;
static size_t structure_capacity;
static struct json_structure current_structure;
static int current_active;
static struct json_message *messages;
static size_t message_count;
static size_t message_capacity;

static void *xmalloc(size_t size)
{
	void *ptr = malloc(size);

	if (ptr == NULL)
	{
		perror("malloc");
		exit(EXIT_FAILURE);
	}
	return ptr;
}

static void *xrealloc(void *ptr, size_t size)
{
	void *new_ptr = realloc(ptr, size);

	if (new_ptr == NULL)
	{
		perror("realloc");
		exit(EXIT_FAILURE);
	}
	return new_ptr;
}

static char *xstrdup(const char *s)
{
	char *copy;

	if (s == NULL)
		return NULL;

	copy = strdup(s);
	if (copy == NULL)
	{
		perror("strdup");
		exit(EXIT_FAILURE);
	}
	return copy;
}

static char *xvasprintf(const char *format, va_list ap)
{
	va_list ap_copy;
	int needed;
	char *buf;

	va_copy(ap_copy, ap);
	needed = vsnprintf(NULL, 0, format, ap_copy);
	va_end(ap_copy);
	if (needed < 0)
	{
		fprintf(stderr, "vsnprintf failed\n");
		exit(EXIT_FAILURE);
	}

	buf = xmalloc((size_t)needed + 1);
	vsnprintf(buf, (size_t)needed + 1, format, ap);
	return buf;
}

static void json_structure_reset(struct json_structure *st)
{
	st->handle = 0;
	st->type = 0;
	st->length = 0;
	st->name = NULL;
	st->lines = NULL;
	st->line_count = 0;
	st->line_capacity = 0;
}

static void json_message_append(enum message_type type, char *text)
{
	if (text == NULL)
		text = xstrdup("");

	if (message_count == message_capacity)
	{
		message_capacity = message_capacity ? message_capacity * 2 : 8;
		messages = xrealloc(messages,
				message_capacity * sizeof(*messages));
	}

	messages[message_count].type = type;
	messages[message_count].text = text;
	message_count++;
}

static void json_line_append(enum line_type type, int indent,
	 const char *name, char *value)
{
	struct json_line *line;

	if (!current_active)
	{
		free(value);
		return;
	}

	if (current_structure.line_count == current_structure.line_capacity)
	{
		current_structure.line_capacity =
			current_structure.line_capacity ?
			current_structure.line_capacity * 2 : 8;
		current_structure.lines = xrealloc(current_structure.lines,
				current_structure.line_capacity * sizeof(*current_structure.lines));
	}

	line = &current_structure.lines[current_structure.line_count++];
	line->type = type;
	line->indent = indent;
	line->name = xstrdup(name);
	line->value = value;
}

static void json_structure_append(void)
{
	if (!current_active)
		return;

	if (structure_count == structure_capacity)
	{
		structure_capacity = structure_capacity ? structure_capacity * 2 : 8;
		structures = xrealloc(structures,
				 structure_capacity * sizeof(*structures));
	}

	structures[structure_count++] = current_structure;
	current_active = 0;
	memset(&current_structure, 0, sizeof(current_structure));
}

static const char *line_type_string(enum line_type type)
{
	switch (type)
	{
	case LINE_ATTR:
		return "attr";
	case LINE_SUBATTR:
		return "subattr";
	case LINE_LIST:
		return "list";
	case LINE_LIST_ITEM:
		return "list-item";
	case LINE_ERROR:
		return "error";
	}
	return "unknown";
}

static const char *message_type_string(enum message_type type)
{
	switch (type)
	{
	case MESSAGE_COMMENT:
		return "comment";
	case MESSAGE_INFO:
		return "info";
	}
	return "other";
}

static void json_output_escape(const char *s)
{
	const unsigned char *p;

	if (s == NULL)
	{
		printf("null");
		return;
	}

	putchar('"');
	for (p = (const unsigned char *)s; *p; p++)
	{
		switch (*p)
		{
		case '\\':
			printf("\\\\");
			break;
		case '\"':
			printf("\\\"");
			break;
		case '\b':
			printf("\\b");
			break;
		case '\f':
			printf("\\f");
			break;
		case '\n':
			printf("\\n");
			break;
		case '\r':
			printf("\\r");
			break;
		case '\t':
			printf("\\t");
			break;
		default:
			if (*p < 0x20)
				printf("\\u%04x", *p);
			else
				putchar(*p);
			break;
		}
	}
	putchar('"');
}

static void json_print_message(const struct json_message *msg)
{
	printf("    {\"type\":\"");
	printf("%s", message_type_string(msg->type));
	printf("\",\"text\":");
	json_output_escape(msg->text);
	printf("}");
}

static void json_print_line(const struct json_line *line)
{
	printf("{\"type\":\"");
	printf("%s", line_type_string(line->type));
	printf("\",\"indent\":%d", line->indent);
	if (line->name)
	{
		printf(",\"name\":");
		json_output_escape(line->name);
	}
	else
	{
		printf(",\"name\":null");
	}
	printf(",\"value\":");
	if (line->value)
		json_output_escape(line->value);
	else
		printf("null");
	printf("}");
}

static void json_print_structure(const struct json_structure *st)
{
	size_t i;

	printf("    {\"handle\":\"0x%04X\",\"type\":%u,\"bytes\":%u",
		st->handle, st->type, st->length);
	if (st->name)
	{
		printf(",\"name\":");
		json_output_escape(st->name);
	}
	else
	{
		printf(",\"name\":null");
	}
	printf(",\"lines\":[");
	if (st->line_count)
		printf("\n");
	for (i = 0; i < st->line_count; i++)
	{
		printf("      ");
		json_print_line(&st->lines[i]);
		if (i + 1 < st->line_count)
			printf(",\n");
		else
			printf("\n");
	}
	if (st->line_count)
		printf("    ]}");
	else
		printf("]}");
}

static void json_free_structure(struct json_structure *st)
{
	size_t i;

	free(st->name);
	for (i = 0; i < st->line_count; i++)
	{
		free(st->lines[i].name);
		free(st->lines[i].value);
	}
	free(st->lines);
}

static void json_free_message(struct json_message *msg)
{
	free(msg->text);
}

void pr_set_json_mode(int enable)
{
	json_mode = enable;
	if (!json_mode)
		return;

	structures = NULL;
	structure_count = 0;
	structure_capacity = 0;
	messages = NULL;
	message_count = 0;
	message_capacity = 0;
	json_structure_reset(&current_structure);
	current_active = 0;
}

void pr_comment(const char *format, ...)
{
	va_list args;

	if (!json_mode)
	{
		printf("# ");
		va_start(args, format);
		vprintf(format, args);
		va_end(args);
		printf("\n");
		return;
	}

	va_start(args, format);
	json_message_append(MESSAGE_COMMENT, xvasprintf(format, args));
	va_end(args);
}

void pr_info(const char *format, ...)
{
	va_list args;

	if (!json_mode)
	{
		va_start(args, format);
		vprintf(format, args);
		va_end(args);
		printf("\n");
		return;
	}

	va_start(args, format);
	json_message_append(MESSAGE_INFO, xvasprintf(format, args));
	va_end(args);
}

void pr_handle(const struct dmi_header *h)
{
	if (!json_mode)
	{
		printf("Handle 0x%04X, DMI type %d, %d bytes\n",
		       h->handle, h->type, h->length);
		return;
	}

	json_structure_append();
	json_structure_reset(&current_structure);
	current_active = 1;
	current_structure.handle = h->handle;
	current_structure.type = h->type;
	current_structure.length = h->length;
}

void pr_handle_name(const char *format, ...)
{
	va_list args;

	if (!json_mode)
	{
		va_start(args, format);
		vprintf(format, args);
		va_end(args);
		printf("\n");
		return;
	}

	if (!current_active)
		return;

	free(current_structure.name);
	va_start(args, format);
	current_structure.name = xvasprintf(format, args);
	va_end(args);
}

void pr_attr(const char *name, const char *format, ...)
{
	va_list args;

	if (!json_mode)
	{
		printf("\t%s: ", name);
		va_start(args, format);
		vprintf(format, args);
		va_end(args);
		printf("\n");
		return;
	}

	va_start(args, format);
	json_line_append(LINE_ATTR, 1, name, xvasprintf(format, args));
	va_end(args);
}

void pr_subattr(const char *name, const char *format, ...)
{
	va_list args;

	if (!json_mode)
	{
		printf("\t\t%s: ", name);
		va_start(args, format);
		vprintf(format, args);
		va_end(args);
		printf("\n");
		return;
	}

	va_start(args, format);
	json_line_append(LINE_SUBATTR, 2, name, xvasprintf(format, args));
	va_end(args);
}

void pr_list_start(const char *name, const char *format, ...)
{
	va_list args;
	char *value = NULL;

	if (!json_mode)
	{
		printf("\t%s:", name);
		if (format)
		{
			printf(" ");
			va_start(args, format);
			vprintf(format, args);
			va_end(args);
		}
		printf("\n");
		return;
	}

	if (format)
	{
		va_start(args, format);
		value = xvasprintf(format, args);
		va_end(args);
	}
	json_line_append(LINE_LIST, 1, name, value);
}

void pr_list_item(const char *format, ...)
{
	va_list args;

	if (!json_mode)
	{
		printf("\t\t");
		va_start(args, format);
		vprintf(format, args);
		va_end(args);
		printf("\n");
		return;
	}

	va_start(args, format);
	json_line_append(LINE_LIST_ITEM, 2, NULL, xvasprintf(format, args));
	va_end(args);
}

void pr_list_end(void)
{
	/* nothing to do for either mode */
}

void pr_sep(void)
{
	if (!json_mode)
	{
		printf("\n");
		return;
	}

	json_structure_append();
}

void pr_struct_err(const char *format, ...)
{
	va_list args;

	if (!json_mode)
	{
		printf("\t");
		va_start(args, format);
		vprintf(format, args);
		va_end(args);
		printf("\n");
		return;
	}

	va_start(args, format);
	json_line_append(LINE_ERROR, 1, NULL, xvasprintf(format, args));
	va_end(args);
}

void pr_output_finish(void)
{
	size_t i;

	if (!json_mode)
		return;

	json_structure_append();

	printf("{\n");
	printf("  \"messages\": [");
	if (message_count)
		printf("\n");
	for (i = 0; i < message_count; i++)
	{
		json_print_message(&messages[i]);
		if (i + 1 < message_count)
			printf(",\n");
		else
			printf("\n");
	}
	if (!message_count)
		printf("],\n");
	else
		printf("  ],\n");

	printf("  \"structures\": [");
	if (structure_count)
		printf("\n");
	for (i = 0; i < structure_count; i++)
	{
		json_print_structure(&structures[i]);
		if (i + 1 < structure_count)
			printf(",\n");
		else
			printf("\n");
	}
	if (!structure_count)
		printf("]\n");
	else
		printf("  ]\n");
	printf("}\n");

	for (i = 0; i < structure_count; i++)
		json_free_structure(&structures[i]);
	free(structures);
	structures = NULL;
	structure_count = 0;
	structure_capacity = 0;

	for (i = 0; i < message_count; i++)
		json_free_message(&messages[i]);
	free(messages);
	messages = NULL;
	message_count = 0;
	message_capacity = 0;
}
