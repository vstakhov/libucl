// Attempts to load a UCL structure from a string
#include <ucl.h>
#include <Python.h>

static PyObject *SchemaError;

/* Strings and keys may contain NUL and do not have to be valid UTF-8 */
static PyObject *
_ucl_string (const char *str, size_t len)
{
	if (str == NULL) {
		str = "";
		len = 0;
	}

#if PY_MAJOR_VERSION < 3
	return PyString_FromStringAndSize (str, (Py_ssize_t)len);
#else
	return PyUnicode_DecodeUTF8 (str, (Py_ssize_t)len, NULL);
#endif
}

/* Returns a new reference, or NULL with a Python exception set */
static PyObject *
_ucl_to_python (ucl_object_t const *obj)
{
	const ucl_object_t *cur;
	ucl_object_iter_t it = NULL;
	PyObject *ret, *key, *val;
	const char *str;
	size_t len = 0;
	int r;

	switch (obj->type) {
	case UCL_INT:
		return PyLong_FromLongLong ((long long)ucl_object_toint (obj));
	case UCL_FLOAT:
	case UCL_TIME:
		return PyFloat_FromDouble (ucl_object_todouble (obj));
	case UCL_STRING:
		str = ucl_object_tolstring (obj, &len);
		return _ucl_string (str, len);
	case UCL_BOOLEAN:
		return PyBool_FromLong (ucl_object_toboolean (obj));
	case UCL_NULL:
		Py_RETURN_NONE;
	case UCL_OBJECT:
		ret = PyDict_New ();

		while (ret != NULL && (cur = ucl_object_iterate (obj, &it, true))) {
			str = ucl_object_keyl (cur, &len);
			key = _ucl_string (str, len);
			val = key != NULL ? _ucl_to_python (cur) : NULL;
			r = val != NULL ? PyDict_SetItem (ret, key, val) : -1;
			Py_XDECREF (key);
			Py_XDECREF (val);

			if (r != 0) {
				Py_CLEAR (ret);
			}
		}

		return ret;
	case UCL_ARRAY:
		ret = PyList_New (0);

		while (ret != NULL && (cur = ucl_object_iterate (obj, &it, true))) {
			val = _ucl_to_python (cur);
			r = val != NULL ? PyList_Append (ret, val) : -1;
			Py_XDECREF (val);

			if (r != 0) {
				Py_CLEAR (ret);
			}
		}

		return ret;
	default:
		PyErr_SetString (PyExc_SystemError, "unhandled type");
		return NULL;
	}
}

static PyObject *
_internal_load_ucl (char *uclstr)
{
	PyObject *ret = NULL;
	ucl_object_t *uclobj;
	struct ucl_parser *parser =
	    ucl_parser_new (UCL_PARSER_NO_TIME|UCL_PARSER_NO_IMPLICIT_ARRAYS);

	if (parser == NULL) {
		return PyErr_NoMemory ();
	}

	if (!ucl_parser_add_string (parser, uclstr, 0) ||
			ucl_parser_get_error (parser) != NULL) {
		const char *err = ucl_parser_get_error (parser);

		PyErr_SetString (PyExc_ValueError, err != NULL ? err : "parse error");
	}
	else {
		uclobj = ucl_parser_get_object (parser);

		if (uclobj != NULL) {
			ret = _ucl_to_python (uclobj);
			ucl_object_unref (uclobj);
		}
		else {
			PyErr_SetString (PyExc_SystemError, "unhandled type");
		}
	}

	ucl_parser_free (parser);

	return ret;
}

static PyObject*
ucl_load (PyObject *self, PyObject *args)
{
	char *uclstr;

	if (PyArg_ParseTuple(args, "z", &uclstr)) {
		if (!uclstr) {
			Py_RETURN_NONE;
		}

		return _internal_load_ucl(uclstr);
	}

	return NULL;
}

/*
 * Get the bytes of a Python string, as UTF-8 if it is an unicode one. They
 * belong to `*holder`, which the caller must release when done with them.
 */
static int
_python_string (PyObject *obj, PyObject **holder, char **str, Py_ssize_t *len)
{
	if (PyUnicode_Check (obj)) {
		*holder = PyUnicode_AsUTF8String (obj);

		if (*holder == NULL) {
			return -1;
		}
	}
	else {
		Py_INCREF (obj);
		*holder = obj;
	}

	return PyBytes_AsStringAndSize (*holder, str, len);
}

static bool
_is_python_string (PyObject *obj)
{
#if PY_MAJOR_VERSION < 3
	if (PyString_Check (obj)) {
		return true;
	}
#endif
	return PyUnicode_Check (obj);
}

/* The most nested containers that the parser accepts, so load() can read them */
#define UCL_PYTHON_MAX_DEPTH 1024

static ucl_object_t *_iterate_python (PyObject *obj, unsigned int depth);

static ucl_object_t *
_iterate_python_dict (PyObject *obj, unsigned int depth)
{
	PyObject *key, *value, *holder;
	Py_ssize_t pos = 0, keylen;
	ucl_object_t *top, *elm;
	char *keystr;
	bool ok = true;

	top = ucl_object_typed_new (UCL_OBJECT);

	if (top == NULL) {
		PyErr_NoMemory ();
		return NULL;
	}

	while (ok && PyDict_Next (obj, &pos, &key, &value)) {
		if (!_is_python_string (key)) {
			PyErr_SetString (PyExc_TypeError, "Unknown key type");
			ok = false;
			break;
		}

		/* Converting a sequence can run code that changes the dict */
		Py_INCREF (key);
		Py_INCREF (value);
		holder = NULL;
		elm = NULL;
		ok = false;

		if (_python_string (key, &holder, &keystr, &keylen) == 0 &&
				(elm = _iterate_python (value, depth)) != NULL) {
			ok = ucl_object_insert_key (top, elm, keystr, (size_t)keylen, true);

			if (!ok) {
				ucl_object_unref (elm);
				PyErr_NoMemory ();
			}
		}

		Py_XDECREF (holder);
		Py_DECREF (value);
		Py_DECREF (key);
	}

	if (!ok) {
		ucl_object_unref (top);
		return NULL;
	}

	return top;
}

static ucl_object_t *
_iterate_python_sequence (PyObject *obj, unsigned int depth)
{
	PyObject *value;
	Py_ssize_t len, pos;
	ucl_object_t *top, *elm;

	len = PySequence_Length (obj);

	if (len < 0) {
		return NULL;
	}

	top = ucl_object_typed_new (UCL_ARRAY);

	if (top == NULL) {
		PyErr_NoMemory ();
		return NULL;
	}

	for (pos = 0; pos < len; pos++) {
		value = PySequence_GetItem (obj, pos);
		elm = value != NULL ? _iterate_python (value, depth) : NULL;
		Py_XDECREF (value);

		if (elm == NULL) {
			ucl_object_unref (top);
			return NULL;
		}

		if (!ucl_array_append (top, elm)) {
			ucl_object_unref (elm);
			ucl_object_unref (top);
			PyErr_NoMemory ();
			return NULL;
		}
	}

	return top;
}

/*
 * Returns a new object, or NULL with a Python exception set. `depth` is the
 * number of containers that `obj` is in.
 */
static ucl_object_t *
_iterate_python (PyObject *obj, unsigned int depth)
{
	ucl_object_t *ret = NULL;

	if (obj == Py_None) {
		ret = ucl_object_new ();
	}
	else if (PyBool_Check (obj)) {
		ret = ucl_object_frombool (obj == Py_True);
	}
#if PY_MAJOR_VERSION < 3
	else if (PyInt_Check (obj)) {
		ret = ucl_object_fromint (PyInt_AsLong (obj));
	}
#endif
	else if (PyLong_Check (obj)) {
		long long num = PyLong_AsLongLong (obj);

		if (num == -1 && PyErr_Occurred ()) {
			return NULL;
		}

		ret = ucl_object_fromint (num);
	}
	else if (PyFloat_Check (obj)) {
		ret = ucl_object_fromdouble (PyFloat_AsDouble (obj));
	}
	else if (_is_python_string (obj)) {
		PyObject *holder = NULL;
		Py_ssize_t len;
		char *str;

		if (_python_string (obj, &holder, &str, &len) == 0) {
			ret = ucl_object_fromlstring (str, (size_t)len);
		}

		Py_XDECREF (holder);
	}
	else if (PyDict_Check (obj) || PySequence_Check (obj)) {
		/*
		 * The containers can be nested too deep, or contain themselves. The
		 * limit of Python depends on its version and not on the stack that is
		 * left, and the emitter and the validator recurse over the result.
		 */
		if (depth >= UCL_PYTHON_MAX_DEPTH) {
#if PY_VERSION_HEX >= 0x03050000
			PyErr_SetString (PyExc_RecursionError,
#else
			PyErr_SetString (PyExc_RuntimeError,
#endif
					"object is nested too deep to convert it to UCL");
			return NULL;
		}

		if (Py_EnterRecursiveCall (" while converting an object to UCL")) {
			return NULL;
		}

		ret = PyDict_Check (obj) ? _iterate_python_dict (obj, depth + 1) :
				_iterate_python_sequence (obj, depth + 1);
		Py_LeaveRecursiveCall ();
	}
	else {
		PyErr_SetString (PyExc_TypeError, "Unhandled object type");
	}

	if (ret == NULL && !PyErr_Occurred ()) {
		PyErr_NoMemory ();
	}

	return ret;
}

static PyObject *
ucl_dump (PyObject *self, PyObject *args)
{
	PyObject *obj;
	ucl_emitter_t emitter;
	ucl_object_t *root = NULL;

	emitter = UCL_EMIT_CONFIG;

	if (!PyArg_ParseTuple(args, "O|i", &obj, &emitter)) {
		PyErr_SetString(PyExc_TypeError, "Unhandled object type");
		return NULL;
	}

	if (emitter >= UCL_EMIT_MAX) {
		PyErr_SetString(PyExc_TypeError, "Invalid emitter type");
		return NULL;
	}

	if (obj == Py_None) {
		Py_RETURN_NONE;
	}

	root = _iterate_python(obj, 0);
	if (root) {
		PyObject *ret;
		unsigned char *buf;
		size_t len = 0;

		if (emitter == UCL_EMIT_MSGPACK || emitter == UCL_EMIT_CBOR) {
			/*
			 * The binary emitters produce arbitrary bytes: container heads
			 * are rarely valid utf-8 and a NUL can appear anywhere, so the
			 * output has to be emitted by length and returned as bytes.
			 * PyUnicode_FromString would raise on the first invalid byte
			 * and truncate at the first NUL otherwise.
			 */
			buf = ucl_object_emit_len (root, emitter, &len);
		}
		else {
			buf = ucl_object_emit (root, emitter);

			if (buf != NULL) {
				len = strlen ((char *)buf);
			}
		}

		ucl_object_unref (root);

		if (buf == NULL) {
			return PyErr_NoMemory ();
		}

#if PY_MAJOR_VERSION < 3
		if (emitter == UCL_EMIT_MSGPACK || emitter == UCL_EMIT_CBOR) {
			ret = PyString_FromStringAndSize ((char *)buf, (Py_ssize_t)len);
		}
		else {
			ret = PyString_FromString ((char *)buf);
		}
#else
		if (emitter == UCL_EMIT_MSGPACK || emitter == UCL_EMIT_CBOR) {
			ret = PyBytes_FromStringAndSize ((char *)buf, (Py_ssize_t)len);
		}
		else {
			ret = PyUnicode_FromStringAndSize ((char *)buf, (Py_ssize_t)len);
		}
#endif
		free(buf);

		return ret;
	}

	return NULL;
}

static PyObject *
ucl_validate (PyObject *self, PyObject *args)
{
	PyObject *dataobj, *schemaobj;
	ucl_object_t *data, *schema;
	bool r;
	struct ucl_schema_error err;

	if (!PyArg_ParseTuple (args, "OO", &schemaobj, &dataobj)) {
		PyErr_SetString (PyExc_TypeError, "Unhandled object type");
		return NULL;
	}

	schema = _iterate_python(schemaobj, 0);
	if (!schema)
		return NULL;

	data = _iterate_python(dataobj, 0);
	if (!data) {
		ucl_object_unref (schema);
		return NULL;
	}

	// validation
	r = ucl_object_validate (schema, data, &err);
	ucl_object_unref (schema);
	ucl_object_unref (data);

	if (!r) {
#if PY_MAJOR_VERSION < 3
		PyErr_SetString (SchemaError, err.msg);
#else
		/* The message has a fixed size, which can cut a character */
		PyObject *msg = PyUnicode_DecodeUTF8 (err.msg,
				(Py_ssize_t)strlen (err.msg), "replace");

		if (msg != NULL) {
			PyErr_SetObject (SchemaError, msg);
			Py_DECREF (msg);
		}
#endif
		return NULL;
	}

	Py_RETURN_TRUE;
}

static PyMethodDef uclMethods[] = {
	{"load", ucl_load, METH_VARARGS, "Load UCL from stream"},
	{"dump", ucl_dump, METH_VARARGS, "Dump UCL to stream"},
	{"validate", ucl_validate, METH_VARARGS, "Validate ucl stream against schema"},
	{NULL, NULL, 0, NULL}
};

static void
init_macros(PyObject *mod)
{
	PyModule_AddIntMacro(mod, UCL_EMIT_JSON);
	PyModule_AddIntMacro(mod, UCL_EMIT_JSON_COMPACT);
	PyModule_AddIntMacro(mod, UCL_EMIT_CONFIG);
	PyModule_AddIntMacro(mod, UCL_EMIT_YAML);
	PyModule_AddIntMacro(mod, UCL_EMIT_MSGPACK);
	PyModule_AddIntMacro(mod, UCL_EMIT_CBOR);

	SchemaError = PyErr_NewException("ucl.SchemaError", NULL, NULL);
	Py_INCREF(SchemaError);
	PyModule_AddObject(mod, "SchemaError", SchemaError);
}

#if PY_MAJOR_VERSION >= 3
static struct PyModuleDef uclmodule = {
	PyModuleDef_HEAD_INIT,
	"ucl",
	NULL,
	-1,
	uclMethods
};

PyMODINIT_FUNC
PyInit_ucl (void)
{
	PyObject *mod = PyModule_Create (&uclmodule);
	init_macros (mod);

	return mod;
}
#else
void initucl (void)
{
	PyObject *mod = Py_InitModule ("ucl", uclMethods);
	init_macros (mod);
}
#endif
