from .compat import unittest
import ucl
import json
import os.path
import glob
import re

TESTS_SCHEMA_FOLDER = '../tests/schema/*.json'

comment_re = re.compile('\/\*((?!\*\/).)*?\*\/', re.DOTALL | re.MULTILINE)
def json_remove_comments(content):
    return comment_re.sub('', content)

class RepeatedKeys(dict):
    """An object that had some key more than once, which a dict cannot have"""

def json_object(pairs):
    res = dict(pairs)
    return res if len(res) == len(pairs) else RepeatedKeys(res)

def has_repeated_keys(data):
    if isinstance(data, dict):
        return isinstance(data, RepeatedKeys) or \
            any(has_repeated_keys(x) for x in data.values())
    return isinstance(data, list) and any(has_repeated_keys(x) for x in data)

class ValidationTest(unittest.TestCase):
    def validate(self, jsonfile):
        def perform_test(schema, data, valid, description):
            msg = '%s (valid=%r)' % (description, valid)
            if valid:
                self.assertTrue(ucl.validate(schema, data), msg)
            else:
                with self.assertRaises(ucl.SchemaError):
                    ucl.validate(schema, data)
                    self.fail(msg) # fail() will be called only if SchemaError is not raised

        with open(jsonfile) as f:
            try:
                # data = json.load(f)
                data = json.loads(json_remove_comments(f.read()),
                                  object_pairs_hook=json_object)
            except ValueError as e:
                raise self.skipTest('Failed to load JSON: %s' % str(e))

            for testgroup in data:
                for test in testgroup['tests']:
                    # These are implicit arrays, which Python has no form for
                    if has_repeated_keys([testgroup['schema'], test['data']]):
                        continue
                    perform_test(testgroup['schema'], test['data'],
                        test['valid'], test['description'])

    def test_unsupported_data(self):
        for schema, data in (({}, { "a" : object() }), ({ "a" : object() }, {})):
            with self.assertRaises(TypeError):
                ucl.validate(schema, data)

    def test_truncated_message(self):
        # The message is cut at some byte of a character for most of these
        for pad in range(4):
            schema = { "required" : ["x" * pad + "\u65e5" * 60] }
            with self.assertRaises(ucl.SchemaError):
                ucl.validate(schema, {})

    @classmethod
    def setupValidationTests(cls):
        """Creates each test dynamically from a folder"""
        def test_gen(filename):
            def run_test(self):
                self.validate(filename)
            return run_test

        for jsonfile in glob.glob(TESTS_SCHEMA_FOLDER):
            testname = os.path.splitext(os.path.basename(jsonfile))[0]
            setattr(cls, 'test_%s' % testname, test_gen(jsonfile))


ValidationTest.setupValidationTests()
