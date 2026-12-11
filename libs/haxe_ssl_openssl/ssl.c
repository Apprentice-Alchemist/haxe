#include <caml/alloc.h>
#include <caml/callback.h>
#include <caml/custom.h>
#include <caml/fail.h>
#include <caml/memory.h>
#include <caml/misc.h>
#include <caml/mlvalues.h>
#include <caml/version.h>
#include <caml/unixsupport.h>

#include <string.h>

#include <openssl/bio.h>
#include <openssl/pem.h>
#include <openssl/ssl.h>
#include <openssl/tls1.h>
#include <openssl/x509.h>
#include <openssl/err.h>

#ifdef _WIN32
#include <windows.h>
#include <wincrypt.h>
#endif

#ifdef __APPLE__
#include <Security/Security.h>
#endif

CAMLnoret void raise_error_with_code(int err) {
  char buf[512];
  if (err != 0) {
    ERR_error_string_n(err, buf, sizeof(buf));
    caml_raise_with_string(*caml_named_value("haxe_ssl_openssl_error"), buf);
  } else {
    caml_raise_with_string(*caml_named_value(
        "haxe_ssl_openssl_error"), "SSL: called raise_error but there is no "
                                  "error in the queue");
  }
}

CAMLnoret void ml_ssl_raise_error() {
  int err = ERR_get_error();
  raise_error_with_code(err);
}

CAMLnoret void ml_ssl_raise_error_string(const char *err) {
  caml_raise_with_string(*caml_named_value("haxe_ssl_openssl_error"), err);
}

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

#ifdef _WIN32
#define USE_PLATFORM_VERIFIER

static WINBOOL add_cert_to_store(X509 *cert, HCERTSTORE store,
                                 PCCERT_CONTEXT *ppCertContext) {
  uint8_t *cert_ptr = NULL;
  int cert_ptr_len = i2d_X509(cert, &cert_ptr);
  if (cert_ptr_len < 0 || cert_ptr == NULL) {
    return FALSE;
  }

  if (!CertAddEncodedCertificateToStore(store, X509_ASN_ENCODING, cert_ptr,
                                        cert_ptr_len, CERT_STORE_ADD_ALWAYS,
                                        ppCertContext)) {
    return FALSE;
  }

  return TRUE;
}

static int cert_verify_cb(X509_STORE_CTX *store_ctx, void *arg) {
  SSL *ssl = X509_STORE_CTX_get_ex_data(store_ctx, SSL_get_ex_data_X509_STORE_CTX_idx());
  X509 *cert = X509_STORE_CTX_get0_cert(store_ctx);
  STACK_OF(X509) *chain = X509_STORE_CTX_get0_untrusted(store_ctx);

  HCERTSTORE store =
      CertOpenStore(CERT_STORE_PROV_MEMORY, 0, 0,
                    CERT_STORE_DEFER_CLOSE_UNTIL_LAST_FREE_FLAG, NULL);
  if (store == NULL) {
    return 0;
  }

  PCCERT_CONTEXT leaf_ctx = {0};

  if (!add_cert_to_store(cert, store, &leaf_ctx)) {
    CertCloseStore(store, 0);
    return 0;
  }

  int chain_length = sk_X509_num(chain);
  for (int i = 0; i < chain_length; i++) {
    X509 *cert = sk_X509_value(chain, i);
    if (!add_cert_to_store(cert, store, NULL)) {
      CertFreeCertificateContext(leaf_ctx);
      CertCloseStore(store, 0);
      return 0;
    }
  }

  PCCERT_CHAIN_CONTEXT chain_context = {0};
  CERT_CHAIN_PARA parameters = {0};
  if (!CertGetCertificateChain(NULL, leaf_ctx, NULL, store, &parameters,
                               CERT_CHAIN_REVOCATION_CHECK_CHAIN, NULL,
                               &chain_context)) {
    CertFreeCertificateContext(leaf_ctx);
    CertCloseStore(store, 0);
    return 0;
  }

  if (chain_context->TrustStatus.dwErrorStatus != CERT_TRUST_NO_ERROR) {
    switch (chain_context->TrustStatus.dwErrorStatus) {
      case CERT_TRUST_IS_NOT_TIME_VALID:
        X509_STORE_CTX_set_error(store_ctx, X509_V_ERR_CERT_HAS_EXPIRED);
        break;
      default:
        X509_STORE_CTX_set_error(store_ctx, X509_V_ERR_UNSPECIFIED);
        break;
    }
    CertFreeCertificateChain(chain_context);
    CertFreeCertificateContext(leaf_ctx);
    CertCloseStore(store, 0);
    return 0;
  }

  WCHAR *wide_host_name = NULL;
  const char *host_name = SSL_get_app_data(ssl);

  if (host_name) {
    int host_name_wc_len = MultiByteToWideChar(CP_UTF8, 0, host_name, -1, NULL, 0);
    if (host_name_wc_len == 0) {
      CertFreeCertificateChain(chain_context);
      CertFreeCertificateContext(leaf_ctx);
      CertCloseStore(store, 0);
      X509_STORE_CTX_set_error(store_ctx, X509_V_ERR_UNSPECIFIED);
      return 0;
    }

    wide_host_name = OPENSSL_malloc(sizeof(WCHAR) * host_name_wc_len);
    if (!wide_host_name) {
      CertFreeCertificateChain(chain_context);
      CertFreeCertificateContext(leaf_ctx);
      CertCloseStore(store, 0);
      X509_STORE_CTX_set_error(store_ctx, X509_V_ERR_OUT_OF_MEM);
      return 0;
    }
    if (MultiByteToWideChar(CP_UTF8, 0, host_name, -1, wide_host_name, host_name_wc_len) == 0) {
      OPENSSL_free(wide_host_name);
      CertFreeCertificateChain(chain_context);
      CertFreeCertificateContext(leaf_ctx);
      CertCloseStore(store, 0);
      return 0;
    }
  }

  SSL_EXTRA_CERT_CHAIN_POLICY_PARA extra_para = {0};
  extra_para.dwAuthType = AUTHTYPE_SERVER;
  extra_para.pwszServerName = wide_host_name;
  extra_para.cbSize = sizeof(extra_para);

  CERT_CHAIN_POLICY_PARA policy_parameters = {0};
  policy_parameters.cbSize = sizeof(policy_parameters);
  policy_parameters.pvExtraPolicyPara = &extra_para;

  CERT_CHAIN_POLICY_STATUS policy_status = {0};
  if (!CertVerifyCertificateChainPolicy(CERT_CHAIN_POLICY_SSL, chain_context,
                                        &policy_parameters, &policy_status)) {
    OPENSSL_free(wide_host_name);
    CertFreeCertificateChain(chain_context);
    CertFreeCertificateContext(leaf_ctx);
    CertCloseStore(store, 0);
    return 0;
  }

  OPENSSL_free(wide_host_name);
  CertFreeCertificateChain(chain_context);
  CertFreeCertificateContext(leaf_ctx);
  CertCloseStore(store, 0);

  if (policy_status.dwError) {
    switch (policy_status.dwError) {
    case TRUST_E_CERT_SIGNATURE:
      X509_STORE_CTX_set_error(store_ctx, X509_V_ERR_UNABLE_TO_VERIFY_LEAF_SIGNATURE);
      break;
    case CRYPT_E_REVOKED:
      X509_STORE_CTX_set_error(store_ctx, X509_V_ERR_CERT_REVOKED);
      break;
    case CERT_E_UNTRUSTEDROOT:
    case CERT_E_UNTRUSTEDTESTROOT:
      X509_STORE_CTX_set_error(store_ctx, X509_V_ERR_CERT_UNTRUSTED);
      break;
    case CERT_E_EXPIRED:
      X509_STORE_CTX_set_error(store_ctx, X509_V_ERR_CERT_HAS_EXPIRED);
      break;
    case CERT_E_CN_NO_MATCH:
      X509_STORE_CTX_set_error(store_ctx, X509_V_ERR_HOSTNAME_MISMATCH);
      break;
    case CERT_E_PURPOSE:
      X509_STORE_CTX_set_error(store_ctx, X509_V_ERR_INVALID_PURPOSE);
      break;
    default:
      X509_STORE_CTX_set_error(store_ctx, X509_V_ERR_UNSPECIFIED);
      break;
    }

    return 0;
  }

  X509_STORE_CTX_set_error(store_ctx, X509_V_OK);
  return 1;
}
#endif
#ifdef __APPLE__
#define USE_PLATFORM_VERIFIER

static void cf_release(void *v) {
  CFRelease(*(CFTypeRef*)v);
}
static void cf_release_if_not_null(void *v) {
  CFTypeRef *ref = v;
  if (*ref) {
    CFRelease(*ref);
  } 
}

static void cf_release_array(CFMutableArrayRef *arr) {

  for (int i = 0; i < CFArrayGetCount(*arr); i++) {
    CFRelease(CFArrayGetValueAtIndex(*arr, i));
  }
  CFRelease(*arr);
}


#define AUTO_RELEASE __attribute__((cleanup(cf_release)))
#define AUTO_RELEASE_ARRAY __attribute__((cleanup(cf_release_array)))
#define AUTO_RELEASE_IF_NOT_NULL __attribute__((cleanup(cf_release_if_not_null)))

static SecCertificateRef x509_to_sec(X509 *cert) {
  uint8_t *cert_ptr = NULL;
  int cert_ptr_len = i2d_X509(cert, &cert_ptr);
  if (cert_ptr_len < 0 || cert_ptr == NULL) {
    return 0;
  }
  CFDataRef cert_data = CFDataCreate(NULL, cert_ptr, cert_ptr_len);
  SecCertificateRef cert_ref = SecCertificateCreateWithData(NULL, cert_data);
  CFRelease(cert_data);
  OPENSSL_free(cert_ptr);
  return cert_ref;
}

static int cert_verify_cb(X509_STORE_CTX *store_ctx, void *arg)
{
  SSL *ssl = X509_STORE_CTX_get_ex_data(store_ctx, SSL_get_ex_data_X509_STORE_CTX_idx());
  X509* cert = X509_STORE_CTX_get0_cert(store_ctx);
  STACK_OF(X509) *chain = X509_STORE_CTX_get0_untrusted(store_ctx);

  AUTO_RELEASE_ARRAY CFMutableArrayRef certs =
      CFArrayCreateMutable(NULL, 0, NULL);
  SecCertificateRef cert_ref = x509_to_sec(cert);
  if (!cert_ref) {
    return 0;
  }
  CFArrayAppendValue(certs, cert_ref);

  int chain_length = sk_X509_num(chain);
  for (int i = 0; i < chain_length; i++) {
    X509 *cert = sk_X509_value(chain, i);
    SecCertificateRef cert_ref = x509_to_sec(cert);
    if (!cert_ref) {
      return 0;
    }
    CFArrayAppendValue(certs, cert_ref);
  }
  
  AUTO_RELEASE_ARRAY CFMutableArrayRef policies = CFArrayCreateMutable(NULL, 1, NULL);
  AUTO_RELEASE CFStringRef hostname = CFStringCreateWithCString(NULL, SSL_get_app_data(ssl), kCFStringEncodingUTF8);
  SecPolicyRef policy = SecPolicyCreateSSL(true, hostname);
  CFArrayAppendValue(policies, policy);
  AUTO_RELEASE_IF_NOT_NULL SecTrustRef trust = NULL;
  OSStatus err = SecTrustCreateWithCertificates(certs, policies, &trust);
  if (err != errSecSuccess) {
    return 0;
  }

  CFErrorRef error;
  if (SecTrustEvaluateWithError(trust, &error)) {
    X509_STORE_CTX_set_error(store_ctx, X509_V_OK);
    return 1;
  }

  X509_STORE_CTX_set_error(store_ctx, X509_V_ERR_APPLICATION_VERIFICATION);
  CFRelease(error);
  return 0;
}
#endif

CAMLprim value ml_ssl_ctx_create(value is_server) {
    CAMLparam1(is_server);

    CAMLlocal1(obj);
    obj = caml_alloc_custom(&ssl_ctx_ops, sizeof(SSL *), 0, 1);
    SSL_CTX *ctx = SSL_CTX_new(Bool_val(is_server) ? TLS_server_method() : TLS_client_method());
    if (!ctx) {
      ml_ssl_raise_error_string("failed to create SSL_CTX");
    }

    Ssl_ctx_val(obj) = ctx;
    CAMLreturn(obj);
}

CAMLprim value ml_ssl_ctx_set_verify_mode(value ctx, value mode) {
    CAMLparam2(ctx, mode);

    int vmode;
    switch (Int_val(mode)) {
        case 0: vmode = SSL_VERIFY_NONE; break;
        case 1: vmode = SSL_VERIFY_NONE; break;
        case 2: vmode = SSL_VERIFY_PEER; break;
    }
    SSL_CTX_set_verify(Ssl_ctx_val(ctx), vmode, NULL);

    CAMLreturn(Val_unit);
}

CAMLprim value ml_ssl_ctx_set_default_verifier(value ctx) {
  CAMLparam1(ctx);

#ifdef USE_PLATFORM_VERIFIER
  SSL_CTX_set_cert_verify_callback(Ssl_ctx_val(ctx), cert_verify_cb, NULL);
#else
  if (!SSL_CTX_set_default_verify_paths(Ssl_ctx_val(ctx))) {
    ml_ssl_raise_error_string("failed to set default verification paths");
  }
#endif

  CAMLreturn(Val_unit);
}

#define Cert_store_val(v) *((X509_STORE **)Data_custom_val(v))

CAMLprim value ml_ssl_ctx_set_cert_store(value ctx, value store) {
  CAMLparam2(ctx, store);

  SSL_CTX_set1_cert_store(Ssl_ctx_val(ctx), Cert_store_val(store));

  CAMLreturn(Val_unit);
}

#define Cert_val(v) *((X509 **)Data_custom_val(v))
#define Key_val(v) *((EVP_PKEY **)Data_custom_val(v))

CAMLprim value ml_ssl_ctx_set_cert_and_key(value vctx, value vcert, value vchain, value vkey) {
  CAMLparam4(vctx, vcert, vchain, vkey);
  CAMLlocal1(tmp);

  SSL_CTX *ctx = Ssl_ctx_val(vctx);
  X509 *cert = Cert_val(vcert);
  EVP_PKEY *pkey = Key_val(vkey);
  SSL_CTX_use_certificate(ctx, cert);
  SSL_CTX_use_PrivateKey(ctx, pkey);
  
  tmp = vchain;

  while (tmp != Val_emptylist) {
    X509 *cert = Cert_val(Field(tmp, 0));
    SSL_CTX_add1_chain_cert(ctx, cert);
    tmp = Field(tmp, 1);
  }

  CAMLreturn(Val_unit);
}

static int caml_sni_callback(SSL *s, int *al, void *arg) {
  CAMLparam0();
  CAMLlocal2(cb, tmp);
  cb = *(value*)arg;

  const char *host_name = SSL_get_servername(s, TLSEXT_NAMETYPE_host_name);
  if (host_name) {
    tmp = caml_callback(cb, caml_alloc_initialized_string(strlen(host_name), host_name));
    if (Is_some(tmp)) {
      tmp = Field(tmp, 0);
      X509 *cert = Cert_val(Field(tmp, 0));
      EVP_PKEY *pkey = Key_val(Field(tmp, 2));
      if (!SSL_use_certificate(s, cert)) {
        ERR_print_errors_fp(stdout);
        *al = SSL_AD_INTERNAL_ERROR;
        CAMLreturnT(int, SSL_TLSEXT_ERR_ALERT_FATAL);
      }
      if (!SSL_use_PrivateKey(s, pkey)) {
        ERR_print_errors_fp(stdout);
        *al = SSL_AD_INTERNAL_ERROR;
        CAMLreturnT(int, SSL_TLSEXT_ERR_ALERT_FATAL);
      }

      tmp = Field(tmp, 1);

      while (tmp != Val_emptylist) {
        X509 *cert = Cert_val(Field(tmp, 0));
        if(!SSL_add1_chain_cert(s, cert)) {
          ERR_print_errors_fp(stdout);
          *al = SSL_AD_INTERNAL_ERROR;
          CAMLreturnT(int, SSL_TLSEXT_ERR_ALERT_FATAL);
        }
        tmp = Field(tmp, 1);
      }
    } else {
      *al = SSL_AD_UNRECOGNIZED_NAME;
      CAMLreturnT(int, SSL_TLSEXT_ERR_ALERT_FATAL);
    }
  }

  CAMLreturnT(int, SSL_TLSEXT_ERR_OK);
}

static int sni_callback(SSL *s, int *al, void *arg) {
  caml_leave_blocking_section();
  int r = caml_sni_callback(s, al, arg);
  caml_enter_blocking_section();
  return r;
}

CAMLprim value ml_ssl_ctx_set_sni_callback(value vctx, value cb) {
  CAMLparam2(vctx, cb);

  value *location = malloc(sizeof(value));
  *location = cb;
  caml_register_generational_global_root(location);
  SSL_CTX *ctx = Ssl_ctx_val(vctx);

  SSL_CTX_set_tlsext_servername_callback(ctx, sni_callback);
  SSL_CTX_set_tlsext_servername_arg(Ssl_ctx_val(vctx), location);

  CAMLreturn(Val_unit);
}

#define Ssl_val(v) *((SSL **)Data_custom_val(v))

static void ml_ssl_finalize(value v) {
  SSL *ssl = Ssl_val(v);
  if (ssl != NULL) {
    char *host_name = SSL_get_app_data(ssl);
    if (host_name) {
      OPENSSL_free(host_name);
    }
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


CAMLprim value ml_ssl_create(value config, value is_server) {
    CAMLparam2(config, is_server);
    CAMLlocal1(obj);
    obj = caml_alloc_custom(&ssl_ops, sizeof(SSL *), 0,
                            1);
    SSL *ssl = SSL_new(Ssl_ctx_val(config));
    if (!ssl) {
      ml_ssl_raise_error_string("failed to create SSL object");
    }

    if (Bool_val(is_server)) {
      SSL_set_accept_state(ssl);
    } else {
      SSL_set_connect_state(ssl);
    }
    Ssl_val(obj) = ssl;
    CAMLreturn(obj);
}

static int read_cb(BIO *b, char *buf, int len) {
  CAMLparam0();
  CAMLlocal3(r, s, vctx);
  vctx = *(value *)BIO_get_data(b);
  BIO_clear_retry_flags(b);
  s = caml_alloc_string(len);
  r = caml_callback2(Field(vctx, 2), Field(vctx, 0), s);
  memcpy(buf, String_val(s), len);
  if (r == -1) {
    BIO_set_retry_read(b);
  }
  CAMLreturnT(int, r);
}

static int write_cb(BIO *b, const char *buf, int len) {
  CAMLparam0();
  CAMLlocal3(r, s, vctx);
  vctx = *(value *)BIO_get_data(b);
  BIO_clear_retry_flags(b);
  s = caml_alloc_initialized_string(len, buf);
  r = caml_callback2(Field(vctx, 1), Field(vctx, 0), s);
  if (r == -1) {
    BIO_set_retry_write(b);
  }
  CAMLreturnT(int, r);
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
      ml_ssl_raise_error_string("failed to set file descriptor");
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
    BIO_meth_set_read(method, read_cb);
    BIO_meth_set_write(method, write_cb);
    BIO_meth_set_destroy(method, destroy_bio);

    BIO* bio = BIO_new(method);
    BIO_set_data(bio, location);

    SSL_set_bio(Ssl_val(conn), bio, bio);

    CAMLreturn(Val_unit);
}

CAMLprim value ml_ssl_set_hostname(value conn, value name) {
    CAMLparam2(conn, name);
    if (!caml_string_is_c_safe(name)) {
      ml_ssl_raise_error_string("invalid hostname (contains zero byte)");
    }
    if (!SSL_set1_host(Ssl_val(conn), String_val(name))) {
      ml_ssl_raise_error_string("failed to set hostname");
    }
    if(!SSL_set_tlsext_host_name(Ssl_val(conn), String_val(name))) {
      ml_ssl_raise_error_string("failed to set Server Name Indication");
    }
    SSL_set_app_data(Ssl_val(conn), OPENSSL_strdup(String_val(name)));
    CAMLreturn(Val_unit);
}

CAMLprim value ml_ssl_handshake(value conn) {
  CAMLparam1(conn);

  SSL *ssl = Ssl_val(conn);
  caml_enter_blocking_section();
  int r = SSL_do_handshake(ssl);
  caml_leave_blocking_section();
  if (r == 1) {
    CAMLreturn(Val_true);
  }
  if (SSL_get_verify_result(ssl) != X509_V_OK) {
    const char *err_str = X509_verify_cert_error_string(SSL_get_verify_result(ssl));
    caml_raise_with_string(*caml_named_value("haxe_ssl_openssl_verify_error"), err_str);
  }
  int err = SSL_get_error(ssl,r);
  if (err == SSL_ERROR_NONE) {
    CAMLreturn(Val_true);
  }
  if (err == SSL_ERROR_WANT_READ || err == SSL_ERROR_WANT_WRITE) {
    CAMLreturn(Val_false);
  }
  if (err == SSL_ERROR_SSL || err == SSL_ERROR_SYSCALL) {
    ERR_print_errors_fp(stderr);
  }

  raise_error_with_code(err);
}

CAMLprim value ml_ssl_read(value conn, value buf, value pos, value len) {
  CAMLparam4(conn, buf, pos, len);
  SSL *s = Ssl_val(conn);
  void *data = Bytes_val(buf) + Int_val(pos);
  int length = Int_val(len);
  caml_enter_blocking_section();
  int r = SSL_read(s, data, length);
  caml_leave_blocking_section();

  if (r <= 0) {
    int err = SSL_get_error(s, r);
    if (err == SSL_ERROR_WANT_READ || err == SSL_ERROR_WANT_WRITE) {
      CAMLreturn(Val_int(-1));
    } else if (err == SSL_ERROR_ZERO_RETURN) {
      CAMLreturn(Val_int(-2));
    }
    raise_error_with_code(err);
  }
  CAMLreturn(Val_int(r));
}

CAMLprim value ml_ssl_write(value conn, value buf, value pos, value len) {
  CAMLparam4(conn, buf, pos, len);
  SSL *s = Ssl_val(conn);
  void *data = Bytes_val(buf) + Int_val(pos);
  int length = Int_val(len);
  caml_enter_blocking_section();
  int r = SSL_write(s, data, length);
  caml_leave_blocking_section();

  if (r <= 0) {
    int err = SSL_get_error(s, r);
    if (err == SSL_ERROR_WANT_READ || err == SSL_ERROR_WANT_WRITE) {
      CAMLreturn(Val_int(-1));
    } else if (err == SSL_ERROR_ZERO_RETURN) {
      CAMLreturn(Val_int(-2));
    }
    raise_error_with_code(err);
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

CAMLprim value ml_ssl_shutdown(value conn) {
  CAMLparam1(conn);

  while (1) {
    int r = SSL_shutdown(Ssl_val(conn));
    if (r == 1) {
      break;
    }
    if (r == 0) {
      continue;
    }
    if (r < 0) {
      int err = SSL_get_error(Ssl_val(conn), r);
      if (err == SSL_ERROR_WANT_READ || err == SSL_ERROR_WANT_WRITE) {
        CAMLreturn(Val_int(-1));
      } else if (err == SSL_ERROR_ZERO_RETURN) {
        CAMLreturn(Val_int(-2));
      }
      raise_error_with_code(err);
    }
  }

  CAMLreturn(Val_unit);
}