"""Bindings for the native verifier used by host and TLS integration tests."""
import ctypes as c


class RsaKey(c.Structure):
    _fields_ = [("length", c.c_size_t), ("modulus", c.c_uint8 * 512)]


class Auth(c.Structure):
    _fields_ = [("root", c.c_void_p), ("root_length", c.c_size_t), ("utc", c.c_uint64),
                ("verified", c.c_bool), ("leaf", RsaKey)]


def bind(lib):
    lib.aether_x509_auth_init.argtypes = [c.POINTER(Auth), c.c_void_p, c.c_size_t, c.c_uint64]
    lib.aether_x509_auth_init.restype = c.c_bool
    lib.aether_x509_chain.argtypes = [c.POINTER(Auth), c.c_char_p, c.c_void_p, c.c_size_t]
    lib.aether_x509_chain.restype = c.c_bool
    lib.aether_x509_signature.argtypes = [c.POINTER(Auth), c.c_uint16, c.c_void_p, c.c_size_t,
                                          c.c_void_p, c.c_size_t]
    lib.aether_x509_signature.restype = c.c_bool
    lib.aether_x509_auth_clear.argtypes = [c.POINTER(Auth)]


def initialize(lib, root, utc):
    bind(lib)
    auth = Auth()
    if not lib.aether_x509_auth_init(c.byref(auth), root, len(root), utc):
        raise ValueError("invalid trust context")
    # Keep the immutable DER buffer alive while the native context references it.
    auth.root_bytes = root
    return auth
