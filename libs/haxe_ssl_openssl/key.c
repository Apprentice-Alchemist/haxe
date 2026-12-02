#include <caml/misc.h>
#include <caml/mlvalues.h>
#include <caml/memory.h>
#include <caml/custom.h>
#include <caml/fail.h>

#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/decoder.h>
#include <openssl/ui.h>

#define Key_val(v) *((EVP_PKEY **)Data_custom_val(v))

static void ml_pkey_finalize(value v)
{
    EVP_PKEY *key = Key_val(v);
    if (key != NULL)
    {
        EVP_PKEY_free(key);
    }
}

static struct custom_operations pkey_ops = {
    .identifier = "ml_ssl_ctx",
    .finalize = ml_pkey_finalize,
    .compare = custom_compare_default,
    .hash = custom_hash_default,
    .serialize = custom_serialize_default,
    .deserialize = custom_deserialize_default,
};

CAMLprim value ml_key_load_file(value file, value is_public, value vpass)
{
    CAMLparam3(file, is_public, vpass);
    CAMLlocal1(vkey);

    BIO *bio = BIO_new_file(String_val(file), "r");

    EVP_PKEY *pkey = NULL;
    OSSL_DECODER_CTX *ctx = OSSL_DECODER_CTX_new_for_pkey(&pkey, NULL, NULL, NULL, EVP_PKEY_KEYPAIR, NULL, NULL);

    if (Is_some(vpass))
    {
        value pass_value = Field(vpass, 0);
        const char *pass = String_val(pass_value);
        OSSL_DECODER_CTX_set_passphrase(ctx, pass, caml_string_length(pass_value));
    }

    if (OSSL_DECODER_from_bio(ctx, bio)) {
        vkey = caml_alloc_custom(&pkey_ops, sizeof(EVP_PKEY *), 0, 1);
        Key_val(vkey) = pkey;
        CAMLreturn(vkey);
    }

 
    caml_failwith("ml_key_load_from_file");
}

CAMLprim value ml_key_read_pem(value data, value is_public, value vpass) {
    CAMLparam3(data, is_public, vpass);
    CAMLlocal1(vkey);

    BIO *mem = BIO_new_mem_buf(Bytes_val(data), caml_string_length(data));

    const char *pass = NULL;
    if (Is_some(vpass)) {
        pass = String_val(Field(vpass, 0));
    }
    EVP_PKEY *key;
    if (Bool_val(is_public)) {
        key = PEM_read_bio_PUBKEY(mem, NULL, NULL, pass);
    } else {
        key = PEM_read_bio_PrivateKey(mem, NULL, NULL, pass);
    }

    vkey = caml_alloc_custom(&pkey_ops, sizeof(EVP_PKEY *), 0, 1);
    Key_val(vkey) = key;

    CAMLreturn(vkey);
}

CAMLprim value ml_key_read_der(value data, value is_public) {
    CAMLparam2(data, is_public);
    CAMLlocal1(vkey);

    EVP_PKEY *key;
    const unsigned char *buf = (void*)Bytes_val(data);
    if (Bool_val(is_public)) {
        key = d2i_PUBKEY(NULL, &buf, caml_string_length(data));
    } else {
        key = d2i_AutoPrivateKey(NULL, &buf, caml_string_length(data));
    }

    vkey = caml_alloc_custom(&pkey_ops, sizeof(EVP_PKEY *), 0, 1);
    Key_val(vkey) = key;

    CAMLreturn(vkey);
}