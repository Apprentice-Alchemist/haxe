#!/bin/sh

set -ex
openssl req -x509 \
    -newkey ec:<(openssl ecparam -name secp384r1) \
    -noenc \
    -keyout ca-key.pem \
    -out ca.pem \
    -not_after 99991231235959Z \
    -subj "/CN=Test Root"

openssl req -x509 \
    -newkey ec:<(openssl ecparam -name secp384r1) \
    -noenc \
    -keyout key.pem \
    -out cert.pem \
    -CA ca.pem -CAkey ca-key.pem \
    -subj "/CN=Test Certificate" \
    -addext "basicConstraints = critical, CA:false" \
    -addext "subjectAltName = IP:127.0.0.1, DNS:localhost" \
    -not_after 99991231235959Z 

openssl req -x509 \
    -newkey ec:<(openssl ecparam -name secp384r1) \
    -noenc \
    -keyout key-foobar.pem \
    -out cert-foobar.pem \
    -CA ca.pem -CAkey ca-key.pem \
    -subj "/CN=Test Certificate" \
    -addext "basicConstraints = critical, CA:false" \
    -addext "subjectAltName = DNS:foobar" \
    -not_after 99991231235959Z 