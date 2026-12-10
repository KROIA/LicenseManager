#pragma once

// Committed schema 4 license (3 seats: '1' without key, '5' and 'a' with the app key 0123456789abcdef x4 wrapped
// for the machine keys 'e' * 64 and 'd' * 64) signed with a throwaway key. Do not regenerate: the point is that
// this exact file keeps loading and verifying.
static const char* const schema4Fixture_publicKey = R"LM(-----BEGIN PUBLIC KEY-----
MIIBIjANBgkqhkiG9w0BAQEFAAOCAQ8AMIIBCgKCAQEA3n6eiaossFufaqZrnRql
LV41m40MCnq/MJek6f5rYZSjMouoR96Lymn6knzbQ/uUgZaBh+osuTSN7uslvqIx
EAzCuFIO7Y4rF4hfX5b7z4NK0cQHdgiqGlw+5O4MoRMGZxnTqkCu8V/PVK0tRG8T
sMK/v4+cdTqmIypnaKTA6OXZtDZP0lHWHM4rLRJIZFeZ6mCmIYrl1DCBIjVZYMNc
uQQLV97Axaa59xjy7B4zZnETgaU1m6eg6HayqyWAAYXML/7/jlmpmTuyooPtYMzg
5OPcLcjop8r+u1Xy8clCZ7CyG2Di0l1hX6V9o25imdYUUrBxiIlo2qsJ2KZZLt+V
+wIDAQAB
-----END PUBLIC KEY-----
)LM";

static const char* const schema4Fixture_license = R"LM({
    "libraryInfo": {
        "version": "02.00.0001"
    },
    "payload": "eyJpc3N1ZWRBdCI6IjIwMjYtMTItMTBUMTI6MDA6MDAiLCJsaWNlbnNlRGF0YSI6eyJlZGl0aW9uIjoicHJvIn0sImxpY2Vuc2VJZCI6IkZJWFRVUkUtU0NIRU1BNCIsIm5hbWUiOiJTY2hlbWE0IEZpeHR1cmUiLCJub25jZSI6IiIsInNjaGVtYSI6NCwic2VhdHMiOlt7ImgiOiIxMTExMTExMTExMTExMTExMTExMTExMTExMTExMTExMTExMTExMTExMTExMTExMTExMTExMTExMTExMTExMTExIiwiayI6IiJ9LHsiaCI6IjU1NTU1NTU1NTU1NTU1NTU1NTU1NTU1NTU1NTU1NTU1NTU1NTU1NTU1NTU1NTU1NTU1NTU1NTU1NTU1NTU1NTUiLCJrIjoiN3VBTVlaeDE3b2JKSTQyYnZ1UzRuYU1RR0l3c3RoUzEzNE1MME8rSSs5ZnBtYlFscGJWQ2k2MGlNSk15eHFMUDFpSFJjeFlXWjM2SDFQWmoifSx7ImgiOiJhYWFhYWFhYWFhYWFhYWFhYWFhYWFhYWFhYWFhYWFhYWFhYWFhYWFhYWFhYWFhYWFhYWFhYWFhYWFhYWFhYWFhIiwiayI6ImJabkRHY09tbDZzckU1cXRzZmI5U1V4NUcrT2IrWHpVQTgraEEyL1ZvdlVUYWNFK3hQUmNZbzVMR0NnSU95cjVHYXE5SC9PS1VOT3gvV1VUIn1dLCJ2YWxpZEZyb20iOiIiLCJ2YWxpZFVudGlsIjoiIn0=",
    "signature": "c2KqZZ6UhMWvJlrOxOCrkn6cA0ja6RBorjee+xMog+LHK5SKQPFMCrq5q46H+1B+g3//DQwYr8F0/w2X2SJjJiHt7EpJxGf3B/5DCiFo4V++CNj5klssfAcfNXYbt3mkW2j0Co2TC/6e/QA0auAyf+2duwTuZnxRXs+c+BkEZDiIXEYO3dPKP4pL1a9ZzVT/ppDRZykeNnlizcYarftO/zbsGPXtRAgPkDuziedB5xqNOXxNDFVDfeInfBBWBnQ57gCwpg1rMKmCSL2Fv6CuiNezQUlZB6Nb9RRwNvam2bTN6acEl373/GTGX4vlINdhcWSyRBuU0K57VsHUk5Pwrw=="
}
)LM";
