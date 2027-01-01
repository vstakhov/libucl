from .compat import unittest
import ucl
import json
import sys
import threading

class DumpTest(unittest.TestCase):
    def test_no_args(self):
        with self.assertRaises(TypeError):
            ucl.dump()

    def test_none(self):
        self.assertEqual(ucl.dump(None), None)

    def test_null(self):
        data = { "a" : None }
        valid = "a = null;\n"
        self.assertEqual(ucl.dump(data), valid)

    def test_int(self):
        data = { "a" : 1 }
        valid = "a = 1;\n"
        self.assertEqual(ucl.dump(data), valid)

    def test_nested_int(self):
        data = { "a" : { "b" : 1 } }
        valid = "a {\n    b = 1;\n}\n"
        self.assertEqual(ucl.dump(data), valid)

    def test_int_array(self):
        data = { "a" : [1,2,3,4] }
        valid = "a [\n    1,\n    2,\n    3,\n    4,\n]\n"
        self.assertEqual(ucl.dump(data), valid)

    def test_str(self):
        data = { "a" : "b" }
        valid = "a = \"b\";\n"
        self.assertEqual(ucl.dump(data), valid)

    @unittest.skipIf(sys.version_info[0] > 2, "Python3 uses unicode only")
    def test_unicode(self):
        data = { unicode("a") : unicode("b") }
        valid = unicode("a = \"b\";\n")
        self.assertEqual(ucl.dump(data), valid)

    def test_float(self):
        data = { "a" : 1.1 }
        valid = "a = 1.100000;\n"
        self.assertEqual(ucl.dump(data), valid)

    def test_boolean(self):
        data = { "a" : True, "b" : False }
        valid = [
            "a = true;\nb = false;\n",
            "b = false;\na = true;\n"
            ]
        self.assertIn(ucl.dump(data), valid)

    def test_empty_ucl(self):
        self.assertEqual(ucl.dump({}), "")

    def test_json(self):
        data = { "a" : 1, "b": "bleh;" }
        valid = [
            '{\n    "a": 1,\n    "b": "bleh;"\n}',
            '{\n    "b": "bleh;",\n    "a": 1\n}'
            ]
        self.assertIn(ucl.dump(data, ucl.UCL_EMIT_JSON), valid)

    def test_msgpack(self):
        # fixmap(1) { "a": 1 } - binary output must come back as bytes
        data = { "a" : 1 }
        self.assertEqual(ucl.dump(data, ucl.UCL_EMIT_MSGPACK),
                         b"\x81\xa1a\x01")

    def test_cbor(self):
        # map(1) { "a": 1 } - binary output must come back as bytes
        data = { "a" : 1 }
        self.assertEqual(ucl.dump(data, ucl.UCL_EMIT_CBOR),
                         b"\xa1\x61a\x01")

    @unittest.skipIf(sys.version_info[0] < 3, 'str is not unicode')
    def test_keys_and_strings(self):
        data = { "key" : "value", "long key " * 20 : "long value " * 20,
                 "\u00e9" : "\u65e5\u672c", "q\"" : "a\nb" }
        res = ucl.dump(data, ucl.UCL_EMIT_JSON)
        self.assertEqual(json.loads(res), data)

    @unittest.skipIf(sys.version_info[0] < 3, 'str is not unicode')
    def test_lone_surrogate(self):
        for data in ("\ud800", ["\ud800"], { "a" : "\ud800" }, { "\ud800" : 1 }):
            with self.assertRaises(UnicodeEncodeError):
                ucl.dump(data)

    def test_int_range(self):
        data = [2 ** 63 - 1, -2 ** 63, -1]
        self.assertEqual(json.loads(ucl.dump(data, ucl.UCL_EMIT_JSON)), data)
        for data in (2 ** 63, [2 ** 63], { "a" : -2 ** 63 - 1 }):
            with self.assertRaises(OverflowError):
                ucl.dump(data)

    def test_nested_unsupported(self):
        for data in ([object()], { "a" : object() }, { "a" : [{ 1 : 2 }] }):
            with self.assertRaises(TypeError):
                ucl.dump(data)

    def test_failing_sequence(self):
        class Broken(list):
            def __getitem__(self, i):
                raise KeyError(i)
        with self.assertRaises(KeyError):
            ucl.dump({ "a" : Broken([1]) })

    def test_dict_changed_while_dumped(self):
        data = {}
        class Clearing(list):
            def __getitem__(self, i):
                data.clear()
                return "x" * 100
        data["a" * 100] = Clearing([1, 2])
        self.assertEqual(json.loads(ucl.dump(data, ucl.UCL_EMIT_JSON)),
                         { "a" * 100 : ["x" * 100] * 2 })

    def test_self_reference(self):
        lst, dct = [], {}
        lst.append(lst)
        dct["a"] = { "b" : [dct] }
        for data in (lst, dct):
            with self.assertRaises(RuntimeError): # RecursionError
                ucl.dump(data)

    def test_control_characters(self):
        # The long one is written as a heredoc by default
        data = { "a" : "x\0\x01\x1b\x7fy", "b" : "line\n" * 20 + "a\0b", "c" : 1 }
        for emitter in (ucl.UCL_EMIT_CONFIG, ucl.UCL_EMIT_JSON,
                        ucl.UCL_EMIT_JSON_COMPACT):
            self.assertEqual(ucl.load(ucl.dump(data, emitter)), data)

    def test_max_depth(self):
        def nested(depth, wrap):
            data = wrap(None)
            for _ in range(depth - 1):
                data = wrap(data)
            return data
        limit = sys.getrecursionlimit()
        sys.setrecursionlimit(10000)
        try:
            for wrap in (lambda x: [x], lambda x: { "a" : x }):
                # As deep as the parser allows
                try:
                    res = ucl.dump(nested(1024, wrap), ucl.UCL_EMIT_JSON_COMPACT)
                except RuntimeError:
                    # Some builds of 3.12 and 3.13 have a lower fixed limit
                    self.skipTest("the recursion limit of Python is too low")
                self.assertEqual(ucl.dump(ucl.load(res), ucl.UCL_EMIT_JSON_COMPACT),
                                 res)
                for depth in (1025, 5000):
                    with self.assertRaises(RuntimeError): # RecursionError
                        ucl.dump(nested(depth, wrap))
        finally:
            sys.setrecursionlimit(limit)

    def test_self_reference_in_thread(self):
        # The stack of a thread can be too small for the limit of Python
        res = []
        def run():
            data = []
            data.append(data)
            try:
                ucl.dump(data)
            except RuntimeError as e: # RecursionError
                res.append(e)
        old = threading.stack_size(1024 * 1024)
        try:
            thread = threading.Thread(target=run)
            thread.start()
            thread.join()
        finally:
            threading.stack_size(old)
        self.assertEqual(len(res), 1)
