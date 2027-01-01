/* Copyright (c) 2026, Vsevolod Stakhov
 * All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are met:
 *       * Redistributions of source code must retain the above copyright
 *         notice, this list of conditions and the following disclaimer.
 *       * Redistributions in binary form must reproduce the above copyright
 *         notice, this list of conditions and the following disclaimer in the
 *         documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED ''AS IS'' AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
 * WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
 * DISCLAIMED. IN NO EVENT SHALL AUTHOR BE LIABLE FOR ANY
 * DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
 * (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
 * LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND
 * ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
 * SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

/*
 * Objects pushed to Lua by the binding, built only with ENABLE_LUA.
 * The values of a repeated key are a table of those values, whatever their
 * types, as the emitters write them: an array among them is one value, not
 * elements to merge with the others.
 */

#include "ucl.h"
#include "lua_ucl.h"

#include <lauxlib.h>
#include <lualib.h>

/* The checks below call the code under test, so they must run in release builds */
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Lua tables of values written as nested braces, keys sorted */
static const char helpers_lua[] =
	"local ucl = require 'ucl'\n"
	"function parse_a(s)\n"
	"  local p = ucl.parser()\n"
	"  assert(p:parse_string(s))\n"
	"  return p:get_object().a\n"
	"end\n"
	"function dump(v)\n"
	"  if type(v) ~= 'table' then return tostring(v) end\n"
	"  local parts = {}\n"
	"  if #v > 0 then\n"
	"    for _, x in ipairs(v) do parts[#parts + 1] = dump(x) end\n"
	"  else\n"
	"    local keys = {}\n"
	"    for k in pairs(v) do keys[#keys + 1] = k end\n"
	"    table.sort(keys)\n"
	"    for _, k in ipairs(keys) do parts[#parts + 1] = k .. '=' .. dump(v[k]) end\n"
	"  end\n"
	"  return '{' .. table.concat(parts, ',') .. '}'\n"
	"end\n";

static lua_State *
make_state(void)
{
	lua_State *L = luaL_newstate();

	assert(L != NULL);
	luaL_openlibs(L);
	lua_getglobal(L, "package");
	lua_getfield(L, -1, "preload");
	lua_pushcfunction(L, luaopen_ucl);
	lua_setfield(L, -2, "ucl");
	lua_pop(L, 2);

	assert(luaL_dostring(L, helpers_lua) == 0);

	return L;
}

static void
check_dump(lua_State *L, const char *what, const char *expect)
{
	const char *got;

	lua_getglobal(L, "dump");
	lua_insert(L, -2);
	assert(lua_pcall(L, 1, 1, 0) == 0);
	got = lua_tostring(L, -1);
	if (got == NULL || strcmp(got, expect) != 0) {
		fprintf(stderr, "%s: got %s, expected %s\n", what,
				got != NULL ? got : "(null)", expect);
		assert(0);
	}
	lua_pop(L, 1);
}

/* A repeated key whose first value is an array was flattened into it */
static void
test_repeated_keys(lua_State *L)
{
	static const struct {
		const char *input;
		const char *expect;
	} cases[] = {
		{"a [1, 2]; a = 5;", "{{1,2},5}"},
		{"a [1, 2]; a [3];", "{{1,2},{3}}"},
		{"a = 5; a [1, 2]; a = 6;", "{5,{1,2},6}"},
		{"a { b [1]; b = 2 };", "{b={{1},2}}"},
		{"a = 5; a = 6;", "{5,6}"},
		{"a { b = 1 }; a { b = 2 };", "{{b=1},{b=2}}"},
		{"a [1, 2];", "{1,2}"},
		{"a [[1], 2];", "{{1},2}"},
	};
	unsigned int i;

	for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		lua_getglobal(L, "parse_a");
		lua_pushstring(L, cases[i].input);
		assert(lua_pcall(L, 1, 1, 0) == 0);
		check_dump(L, cases[i].input, cases[i].expect);
	}
}

/* The error was taken from the parser of the data, which has none */
static void
test_validate_schema_error(lua_State *L)
{
	static const char code[] =
			"local p = require('ucl').parser()\n"
			"assert(p:parse_string('a = 1'))\n"
			"local res, err = p:validate('/nonexistent/schema.json')\n"
			"assert(res == false)\n"
			"assert(err:find('cannot open file', 1, true), err)\n";

	if (luaL_dostring(L, code) != 0) {
		fprintf(stderr, "schema error: %s\n", lua_tostring(L, -1));
		assert(0);
	}
}

/* The external refs validate() returns were released twice */
static void
test_validate_ext_refs(lua_State *L)
{
	static const char code[] =
			"local ucl = require 'ucl'\n"
			"local function wrap(s)\n"
			"  local p = ucl.parser()\n"
			"  assert(p:parse_string(s))\n"
			"  return p:get_object_wrapped()\n"
			"end\n"
			"local obj, refs = wrap('{\"a\": 1}'), wrap('{\"b\": 2}')\n"
			"local function check(expect, ...)\n"
			"  local res, _, out = obj:validate(...)\n"
			"  assert(res == expect)\n"
			"  out = nil\n"
			"  collectgarbage()\n"
			"  collectgarbage()\n"
			"  assert(refs:tostring() == '{\"b\":2}')\n"
			"end\n"
			"check(true, wrap('{\"type\": \"object\"}'), refs)\n"
			"check(false, wrap('{\"type\": \"array\"}'), refs)\n"
			"check(false, wrap('{\"type\": \"object\"}'), '#/none', refs)\n";

	if (luaL_dostring(L, code) != 0) {
		fprintf(stderr, "ext_refs: %s\n", lua_tostring(L, -1));
		assert(0);
	}
}

/*
 * ucl_object_push_lua_filter_nil() pushed each value of a repeated key as
 * the values from it to the last one, and left their nulls as they were
 */
static void
test_filter_nil(lua_State *L)
{
	struct ucl_parser *parser = ucl_parser_new(0);
	ucl_object_t *top;

	assert(parser != NULL);
	assert(ucl_parser_add_string(parser, "a = 5; a = null; a [null];", 0));
	top = ucl_parser_get_object(parser);
	assert(top != NULL);
	ucl_parser_free(parser);

	ucl_object_push_lua_filter_nil(L, ucl_object_lookup(top, "a"), true);
	check_dump(L, "filter_nil", "{5,false,{false}}");
	ucl_object_unref(top);
}

static void
run_lua(lua_State *L, const char *what, const char *code)
{
	if (luaL_dostring(L, code) != 0) {
		fprintf(stderr, "%s: %s\n", what, lua_tostring(L, -1));
		assert(0);
	}
	lua_settop(L, 0);
}

/*
 * Each level of a nested value took slots of the Lua stack that were never
 * reserved, so a document of 45 nested arrays was enough to write past its end
 */
static void
test_deep_nesting(lua_State *L)
{
	run_lua(L, "deep push",
			"local ucl = require 'ucl'\n"
			"local function check(p, open, leaf, close, key, n)\n"
			"  assert(p:parse_string(open:rep(n) .. leaf .. close:rep(n)))\n"
			"  local o = p:get_object()\n"
			"  for i = 1, n do assert(type(o) == 'table', i); o = o[key] end\n"
			"  assert(type(o) ~= 'table')\n"
			"end\n"
			"check(ucl.untrusted_parser(), '[', '1', ']', 1, 64)\n"
			"check(ucl.untrusted_parser(), '{\"a\":', '1', '}', 'a', 64)\n"
			"check(ucl.parser(), '[', '1', ']', 1, 500)\n"
			"check(ucl.parser(), '{\"a\":', '1', '}', 'a', 500)\n");
	run_lua(L, "deep import",
			"local ucl = require 'ucl'\n"
			"for _, k in ipairs({'a', 1}) do\n"
			"  local t = {}\n"
			"  for i = 2, 500 do t = {[k] = t} end\n"
			"  local s = ucl.to_json(t, true)\n"
			"  local p = ucl.parser()\n"
			"  assert(p:parse_string(s))\n"
			"  assert(ucl.to_json(p:get_object(), true) == s)\n"
			"end\n");
}

/* A table that contains itself was converted until the stack was exhausted */
static void
test_cyclic_table(lua_State *L)
{
	static const char *const cases[] = {
		"local t = {}; t.a = t; return t",
		"local t = {1, 2}; t[3] = t; return t",
		"local t = {}; t.a = {b = {1, {c = t}}, d = 'x'}; return t",
	};
	unsigned int i;

	for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		assert(luaL_dostring(L, cases[i]) == 0);
		assert(lua_gettop(L) == 1);
		assert(ucl_object_lua_import(L, 1) == NULL);
		assert(lua_gettop(L) == 1);
		assert(ucl_object_lua_import_escape(L, -1) == NULL);
		assert(lua_gettop(L) == 1);
		lua_settop(L, 0);
	}
}

/* What the parser accepts has to survive both conversions, and no more */
static void
test_depth_limits(lua_State *L)
{
	run_lua(L, "depth limits",
			"local ucl = require 'ucl'\n"
			"local function roundtrip(s)\n"
			"  local p = ucl.parser()\n"
			"  assert(p:parse_string(s))\n"
			"  local out = ucl.to_json(p:get_object(), true)\n"
			"  assert(type(out) == 'string')\n"
			"  return out\n"
			"end\n"
			"local s = ('['):rep(1024) .. (']'):rep(1024)\n"
			"assert(roundtrip(s) == s)\n"
			"s = ('{\"a\":'):rep(1023) .. '{}' .. ('}'):rep(1023)\n"
			"assert(roundtrip(s) == s)\n"
			/* Each level of these is an object and the values of its key */
			"roundtrip(('a {'):rep(1000) .. 'a = 1;' .. ('} a = 2;'):rep(999) .. '}')\n");
	run_lua(L, "same limit",
			"local ucl = require 'ucl'\n"
			"for _, leaf in ipairs({'', '1'}) do\n"
			"  local s = ('['):rep(2048) .. leaf .. (']'):rep(2048)\n"
			"  local p = ucl.untrusted_parser({max_depth = 0})\n"
			"  assert(p:parse_string(s))\n"
			"  assert(ucl.to_json(p:get_object(), true) == s)\n"
			"  p = ucl.untrusted_parser({max_depth = 0})\n"
			"  assert(p:parse_string('[' .. s .. ']'))\n"
			"  assert(not pcall(p.get_object, p))\n"
			"end\n");
	run_lua(L, "unlimited parser",
			"local ucl = require 'ucl'\n"
			"local p = ucl.untrusted_parser({max_depth = 0})\n"
			"assert(p:parse_string(('['):rep(100000) .. (']'):rep(100000)))\n"
			"local ok, err = pcall(p.get_object, p)\n"
			"assert(not ok and err:find('nested too deep'), err)\n"
			"assert(p:get_object_wrapped())\n");
}

/* Pushing a binary string read its length from a NULL pointer */
static void
test_binary_strings(lua_State *L)
{
	run_lua(L, "binary strings",
			"local ucl = require 'ucl'\n"
			"local function check(s, fmt, expect)\n"
			"  local p = ucl.untrusted_parser()\n"
			"  assert(p:parse_string(s, fmt))\n"
			"  local o = p:get_object()\n"
			"  assert(#o == 1 and o[1] == expect, fmt)\n"
			"  assert(p:get_object_wrapped():unwrap()[1] == expect, fmt)\n"
			"end\n"
			"check('\\145\\196\\003a\\000b', 'msgpack', 'a\\000b')\n"
			"check('\\145\\196\\000', 'msgpack', '')\n"
			"check('\\129\\067a\\000b', 'cbor', 'a\\000b')\n"
			"check('(3:abc)', 'csexp', 'abc')\n");
}

/* __gen_ucl took its arguments from fixed slots and dropped what was there */
static void
test_gen_ucl(lua_State *L)
{
	run_lua(L, "__gen_ucl",
			"local ucl = require 'ucl'\n"
			"local function gen(f) return setmetatable({}, {__gen_ucl = f}) end\n"
			"local x = gen(function(t) assert(type(t) == 'table'); return {'g'} end)\n"
			"assert(ucl.to_json({x, x, 1}, true) == '[[\"g\"],[\"g\"],1]')\n"
			"assert(ucl.to_json({a = {b = x}}, true) == '{\"a\":{\"b\":[\"g\"]}}')\n"
			"assert(ucl.to_json({gen(function() return x end)}, true) == '[[\"g\"]]')\n"
			"assert(ucl.to_json({gen(true), 1}, true) == '[1]')\n"
			/* One that returns itself is stopped by the limit */
			"assert(ucl.to_json({gen(function(t) return t end)}) == nil)\n"
			"local e = {}\n"
			"local ok, err = pcall(ucl.to_json, {{1}, gen(function() error(e) end)})\n"
			"assert(not ok and err == e)\n");
}

static void
test_import_keys(lua_State *L)
{
	run_lua(L, "import keys",
			"local ucl = require 'ucl'\n"
			"local function parse(s)\n"
			"  local p = ucl.parser()\n"
			"  assert(p:parse_string(s))\n"
			"  return p:get_object()\n"
			"end\n"
			/* All the values of a repeated key are kept without the key too */
			"local a = parse('a = 1; a = 2; a = 3').a\n"
			"assert(ucl.to_json(a, true) == '[1,2,3]')\n"
			"assert(ucl.to_json({a, 4}, true) == '[[1,2,3],4]')\n"
			"assert(ucl.to_json({x = a}, true) == '{\"x\":[1,2,3]}')\n"
			/* and each is emitted with the key escaped */
			"local o = parse('{\"x = 1; evil\": true, \"x = 1; evil\": false}')\n"
			"o = parse(ucl.to_config(o))\n"
			"assert(o.x == nil and o.evil == nil)\n"
			"assert(o['x = 1; evil'][1] == true and o['x = 1; evil'][2] == false)\n"
			/* without merging objects */
			"o = parse('a { b = 1 } a { c = 2 }')\n"
			"assert(ucl.to_json(o, true) == '{\"a\":[{\"b\":1},{\"c\":2}]}')\n"
			"assert(ucl.to_json({[true] = {1}, x = 1}, true) == '{\"x\":1}')\n");
}

/* Emitting a function cleared the stack of the caller */
static void
test_emit_function(lua_State *L)
{
	ucl_object_t *obj;
	unsigned char *out;

	assert(luaL_dostring(L, "return {function() return 'res' end}") == 0);
	obj = ucl_object_lua_import(L, 1);
	assert(obj != NULL);
	lua_pushinteger(L, 42);

	out = ucl_object_emit(obj, UCL_EMIT_JSON_COMPACT);
	assert(out != NULL && strcmp((char *) out, "[\"res\"]") == 0);
	assert(lua_gettop(L) == 2 && lua_tointeger(L, 2) == 42);

	free(out);
	ucl_object_unref(obj);
	lua_settop(L, 0);
}

/* The methods include __gc, and calling it left a pointer to freed memory */
static void
test_explicit_gc(lua_State *L)
{
	run_lua(L, "parser closed by a finalizer",
			"local p = require('ucl').parser()\n"
			"assert(p:parse_string('{\"a\": [' .. ('{\"b\": 1},'):rep(20000) .. '1]}'))\n"
			"local done = false\n"
			"local mt = {__gc = function() if not done then done = true; p:__gc() end end}\n"
			"setmetatable({}, mt)\n"
			"local o = p:get_object()\n"
			"assert(#o.a == 20001 and o.a[20000].b == 1)\n");
	run_lua(L, "explicit __gc",
			"local p = require('ucl').parser()\n"
			"assert(p:parse_string('a = 1'))\n"
			"local o = p:get_object_wrapped()\n"
			"p:__gc(); p:__gc()\n"
			"assert(o:tostring() == '{\"a\":1}')\n"
			"assert(p:get_object() == nil and p:get_object_wrapped() == nil)\n"
			"assert(p:parse_string('a = 1') == false)\n"
			"assert(p:validate({}) == false)\n"
			"assert(not pcall(p.get_limits, p))\n"
			"o:__gc(); o:__gc()\n"
			"assert(o:tostring() == nil and o:unwrap() == nil)\n"
			"assert(o:validate(o) == false)\n");
}

/* Any userdata but ucl.null was read as a text of rspamd */
static void
test_userdata(lua_State *L)
{
	static const char null_code[] =
			"local ucl = require 'ucl'\n"
			"assert(ucl.to_json({a = ucl.null, b = 1}, true):find('\"a\":null', 1, true))\n";
	lua_State *other;

	run_lua(L, "userdata",
			"local ucl = require 'ucl'\n"
			"local p = ucl.parser()\n"
			"assert(p:parse_string('a = [1, {b = c}]'))\n"
			"local o = p:get_object_wrapped()\n"
			"assert(ucl.to_json({o, o}, true) == "
			"'[{\"a\":[1,{\"b\":\"c\"}]},{\"a\":[1,{\"b\":\"c\"}]}]')\n"
			"assert(ucl.to_json({x = o}, true) == '{\"x\":{\"a\":[1,{\"b\":\"c\"}]}}')\n"
			"assert(ucl.to_json(o, true) == o:tostring())\n"
			"assert(ucl.to_json({io.stdout, p, 1}, true) == '[null,null,1]')\n"
			"assert(not pcall(p.parse_text, p, io.stdout))\n"
			"o:__gc()\n"
			"assert(ucl.to_json({o}, true) == '[null]')\n");

	/* ucl.null was compared with that of the last state */
	other = make_state();
	run_lua(L, "null of the first state", null_code);
	run_lua(other, "null of the second state", null_code);
	lua_close(other);
}

/* A function kept the state of the coroutine it was imported in */
static void
test_function_of_coroutine(lua_State *L)
{
	lua_State *co = lua_newthread(L);
	ucl_object_t *obj;
	unsigned char *out;

	assert(luaL_dostring(co, "return {function() return 'res' end}") == 0);
	obj = ucl_object_lua_import(co, 1);
	assert(obj != NULL);
	lua_settop(L, 0);
	lua_gc(L, LUA_GCCOLLECT, 0);
	lua_gc(L, LUA_GCCOLLECT, 0);

	out = ucl_object_emit(obj, UCL_EMIT_JSON_COMPACT);
	assert(out != NULL && strcmp((char *) out, "[\"res\"]") == 0);
	free(out);
	ucl_object_unref(obj);
}

/* The tables of get_object() took themselves for wrapped objects */
static void
test_table_tostring(lua_State *L)
{
	run_lua(L, "tostring",
			"local p = require('ucl').parser()\n"
			"assert(p:parse_string('a = 1; a = 2; b = [3]'))\n"
			"local o = p:get_object()\n"
			"assert(tostring(o.a) == '[1,2]')\n"
			"assert(tostring(o.b) == '[3]')\n"
			"o.a = nil\n"
			"assert(tostring(o) == '{\"b\":[3]}')\n"
			"o.o = o\n"
			"assert(tostring(o):find('^table: '))\n");
}

int main(int argc, char **argv)
{
	lua_State *L;

	(void) argc;
	(void) argv;

	L = make_state();
	test_repeated_keys(L);
	test_validate_ext_refs(L);
	test_validate_schema_error(L);
	test_filter_nil(L);
	test_deep_nesting(L);
	test_cyclic_table(L);
	test_depth_limits(L);
	test_binary_strings(L);
	test_gen_ucl(L);
	test_import_keys(L);
	test_emit_function(L);
	test_explicit_gc(L);
	test_userdata(L);
	test_function_of_coroutine(L);
	test_table_tostring(L);
	lua_close(L);

	printf("All lua tests passed\n");

	return 0;
}
