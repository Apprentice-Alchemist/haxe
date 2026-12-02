#include <caml/alloc.h>
#include <caml/callback.h>
#include <caml/custom.h>
#include <caml/fail.h>
#include <caml/memory.h>
#include <caml/misc.h>
#include <caml/mlvalues.h>
#include <caml/version.h>
#include <caml/unixsupport.h>

#include <openssl/bio.h>
#include <openssl/pem.h>
#include <openssl/ssl.h>
#include <openssl/tls1.h>
#include <openssl/x509.h>
#include <openssl/err.h>

#define Ssl_ctx_val(v) *((SSL_CTX **)Data_custom_val(v))

static void ml_ssl_ctx_finalize(value v) {
  SSL_CTX *ssl_context = Ssl_ctx_val(v);
  if (ssl_context != NULL) {
    SSL_CTX_free(ssl_context);
  }
}

static struct custom_operations ssl_ctx_ops = {
    .identifier = "ml_ssl_ctx",
    .finalize = ml_ssl_ctx_finalize,
    .compare = custom_compare_default,
    .hash = custom_hash_default,
    .serialize = custom_serialize_default,
    .deserialize = custom_deserialize_default,
};

CAMLprim value ml_ssl_ctx_create(value is_server) {
    CAMLparam1(is_server);

    CAMLlocal1(obj);
    obj = caml_alloc_custom(&ssl_ctx_ops, sizeof(SSL *), 0, 1);
    if (Bool_val(is_server)) {
      caml_failwith("ssl server not supported (yet)");
    }
    SSL_CTX *ctx = SSL_CTX_new(TLS_client_method());
    if (!ctx) {
        caml_failwith("failed to create SSL_CTX");
    }
    if (!SSL_CTX_set_default_verify_paths(ctx)) {
      caml_failwith("SSL_CTX_set_default_verify_paths");
    }
    Ssl_ctx_val(obj) = ctx;
    CAMLreturn(obj);
}

CAMLprim value ml_ssl_ctx_set_verify_mode(value ctx, value mode) {
    CAMLparam2(ctx, mode);

    int vmode;
    switch (Val_int(mode)) {
        case 0: vmode = SSL_VERIFY_NONE;
        case 1: vmode = SSL_VERIFY_NONE;
        case 2: vmode = SSL_VERIFY_PEER;
    }
    SSL_CTX_set_verify(Ssl_ctx_val(ctx), vmode, NULL);

    CAMLreturn(Val_unit);
}

#define Cert_store_val(v) *((X509_STORE **)Data_custom_val(v))

CAMLprim value ml_ssl_ctx_set_cert_store(value ctx, value store) {
  CAMLparam2(ctx, store);

  SSL_CTX_set1_cert_store(Ssl_ctx_val(ctx), Cert_store_val(store));

  CAMLreturn(Val_unit);
}

#define Ssl_val(v) *((SSL **)Data_custom_val(v))

static void ml_ssl_finalize(value v) {
  SSL *ssl = Ssl_val(v);
  if (ssl != NULL) {
    SSL_free(ssl);
  }
}

static struct custom_operations ssl_ops = {
    .identifier = "ml_ssl",
    .finalize = ml_ssl_finalize,
    .compare = custom_compare_default,
    .hash = custom_hash_default,
    .serialize = custom_serialize_default,
    .deserialize = custom_deserialize_default,
};


CAMLprim value ml_ssl_create(value config) {
    CAMLparam1(config);
    CAMLlocal1(obj);
    obj = caml_alloc_custom(&ssl_ops, sizeof(SSL *), 0,
                            1);
    SSL *ssl = SSL_new(Ssl_ctx_val(config));
    if (!ssl) {
        caml_failwith("failed to create SSL");
    }
    // TODO: change this when adding server support
    SSL_set_connect_state(ssl);
    Ssl_val(obj) = ssl;
    CAMLreturn(obj);
}

static int read_cb(BIO *b, char *buf, size_t len, size_t * read) {
  CAMLparam0();
  CAMLlocal3(r, s, vctx);
  vctx = *(value *)BIO_get_data(b);
  s = caml_alloc_string(len);
  r = caml_callback2(Field(vctx, 2), Field(vctx, 0), s);
  memcpy(buf, String_val(s), len);
  *read = Val_int(r);
  CAMLreturnT(int, 1);
}

static int write_cb(BIO *b, const char *buf, size_t len, size_t * written) {
  CAMLparam0();
  CAMLlocal3(r, s, vctx);
  vctx = *(value *)BIO_get_data(b);
  s = caml_alloc_initialized_string(len, buf);
  r = caml_callback2(Field(vctx, 1), Field(vctx, 0), s);
  *written = Val_int(r);
  CAMLreturnT(int, 1);
}

static int destroy_bio(BIO *b) {
#if ((OCAML_VERSION_MAJOR > 5) || ((OCAML_VERSION_MAJOR == 5) && (OCAML_VERSION_MINOR >= 4)))
    value *data = BIO_get_data(b);
    caml_remove_generational_global_root(data);
    free(data);
#endif
    return 1;
}

CAMLprim value ml_ssl_set_socket(value conn, value vsocket) {
    CAMLparam2(conn, vsocket);
    #ifdef Socket_val
    SOCKET socket = Socket_val(vsocket);
    #else
    int socket = Int_val(vsocket);
    #endif
    if (!SSL_set_fd(Ssl_val(conn), socket)) {
      caml_failwith("SSL_set_fd");
    }
    CAMLreturn(Val_unit);
}

CAMLprim value ml_ssl_set_bio(value conn, value v, value send, value recv) {
    CAMLparam4(conn, v, send, recv);

    CAMLlocal1(ctx);
    ctx = caml_alloc(3, 0);
    Store_field(ctx, 0, v);
    Store_field(ctx, 1, send);
    Store_field(ctx, 2, recv);

    value *location = malloc(sizeof(value));
    *location = ctx;
    caml_register_generational_global_root(location);

    BIO_METHOD *method = BIO_meth_new(BIO_TYPE_NONE, "callbacks");
    BIO_meth_set_read_ex(method, read_cb);
    BIO_meth_set_write_ex(method, write_cb);
    BIO_meth_set_destroy(method, destroy_bio);

    BIO* bio = BIO_new(method);
    BIO_set_data(bio, location);

    SSL_set_bio(Ssl_val(conn), bio, bio);

    CAMLreturn(Val_unit);
}

CAMLprim value ml_ssl_set_hostname(value conn, value name) {
    CAMLparam2(conn, name);
    if (!SSL_set1_host(Ssl_val(conn), String_val(name))) {
      caml_failwith("SSL_set1_host");
    }
    if(!SSL_set_tlsext_host_name(Ssl_val(conn), String_val(name))) {
      caml_failwith("SSL_set_tlsext_host_name");
    }
    CAMLreturn(Val_unit);
}

CAMLprim value ml_ssl_handshake(value conn) {
  CAMLparam1(conn);

  SSL *ssl = Ssl_val(conn);

  int r = SSL_do_handshake(ssl);
  if (r == 1) {
    CAMLreturn(Val_true);
  }
  if (SSL_get_verify_result(ssl) != X509_V_OK)
    printf("Verify error: %s\n",
           X509_verify_cert_error_string(SSL_get_verify_result(ssl)));
  int err = SSL_get_error(ssl,r);
  if (err == SSL_ERROR_NONE) {
    CAMLreturn(Val_true);
  }
  if (err == SSL_ERROR_WANT_READ || err == SSL_ERROR_WANT_WRITE) {
    CAMLreturn(Val_false);
  }

  caml_failwith("SSL_do_handshake");
}

CAMLprim value ml_ssl_read(value conn, value buf, value pos, value len) {
  CAMLparam4(conn, buf, pos, len);
  int r = SSL_read(Ssl_val(conn), Bytes_val(buf) + Int_val(pos), Int_val(len));

  if (r <= 0) {
    caml_failwith("SSL_read failed");
  }
  CAMLreturn(Val_int(r));
}

CAMLprim value ml_ssl_write(value conn, value buf, value pos, value len) {
  CAMLparam4(conn, buf, pos, len);
  int r = SSL_write(Ssl_val(conn), Bytes_val(buf) + Int_val(pos), Int_val(len));

  if (r <= 0) {
    caml_failwith("SSL_write failed");
  }
  CAMLreturn(Val_int(r));
}

value ml_cert_to_value(X509 *cert);

CAMLprim value ml_ssl_get_peer_certificate(value conn) {
  CAMLparam1(conn);

  X509 *peer_cert = SSL_get1_peer_certificate(Ssl_val(conn));

  if (!peer_cert) {
    CAMLreturn(Val_none);
  }

  CAMLreturn(caml_alloc_some(ml_cert_to_value(peer_cert)));
}