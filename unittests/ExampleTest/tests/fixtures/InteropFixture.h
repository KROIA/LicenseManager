// Generated from server/cloudflare/test/fixtures/interop.json (produced by the Worker code). Do not edit.
// Regenerate from the repo root (output = everything below this comment):
//   node -e "const f=require('./server/cloudflare/test/fixtures/interop.json'),B=String.fromCharCode(92),Q=String.fromCharCode(34);const e=s=>[...Buffer.from(String(s))].map(b=>b>=32&&b<127&&b!=92&&b!=34&&b!=63?String.fromCharCode(b):B+b.toString(8).padStart(3,'0')).join('');console.log('#pragma once'+String.fromCharCode(10));for(const k of ['publicKeyPem','licenseId','hardwareId','machineKey','appKeyHex','nonce','issuedAt','validUntil','nowIso','name','licenseFile'])console.log('static const char* const interop_'+k+' = '+Q+e(f[k])+Q+';')"
#pragma once

static const char* const interop_publicKeyPem = "-----BEGIN PUBLIC KEY-----\012MIIBIjANBgkqhkiG9w0BAQEFAAOCAQ8AMIIBCgKCAQEAyuGHTx7rWAjH9PsBvdBS\012hxuXG2TSpD0RfoHLENrz6qt/KOrvU23Zz42jLDg8gp96Ji2KO5RhKvKYAAH1sFtU\012a2WHXD1PX1izpcyQAtR9vlpMIovvYeiT/XkOt/ZAuS5ryu6nOgdlFWvhGtdufQqr\012jUTpZEF/QeL2HuM4aW5EBgQjpk+lzz4fGax7+AHx13rGOVadhosX7Iyfuu3yIDEN\012JXlOjpbmGDRJbHvU/0CpyGr7MH9ZD+Llm9vCBAKgDcMBUOf5mEpk18gJFkIGfu92\012HFiaelEYJBomI+Wjbwi5/9+QZBbh+eUKal/REDMUyxoizQi6q/yJ6GS3O5ebhM2u\012DQIDAQAB\012-----END PUBLIC KEY-----\012";
static const char* const interop_licenseId = "FixtureLicense_0123456789abcdef";
static const char* const interop_hardwareId = "a1a1a1a1a1a1a1a1a1a1a1a1a1a1a1a1a1a1a1a1a1a1a1a1a1a1a1a1a1a1a1a1";
static const char* const interop_machineKey = "b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2b2";
static const char* const interop_appKeyHex = "c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3c3";
static const char* const interop_nonce = "fixtureNonce_0123456789";
static const char* const interop_issuedAt = "2026-01-01T00:00:00";
static const char* const interop_validUntil = "2026-01-15T00:00:00";
static const char* const interop_nowIso = "2026-01-02T00:00:00";
static const char* const interop_name = "Fixture Customer";
static const char* const interop_licenseFile = "{\042payload\042:\042eyJzY2hlbWEiOjMsImxpY2Vuc2VJZCI6IkZpeHR1cmVMaWNlbnNlXzAxMjM0NTY3ODlhYmNkZWYiLCJuYW1lIjoiRml4dHVyZSBDdXN0b21lciIsImxpY2Vuc2VEYXRhIjp7ImVkaXRpb24iOiJwcm8iLCJ1bWxhdXQiOiJHcsO8w59lIn0sImhhcmR3YXJlSWQiOiJhMWExYTFhMWExYTFhMWExYTFhMWExYTFhMWExYTFhMWExYTFhMWExYTFhMWExYTFhMWExYTFhMWExYTFhMWExIiwidmFsaWRGcm9tIjoiIiwidmFsaWRVbnRpbCI6IjIwMjYtMDEtMTVUMDA6MDA6MDAiLCJpc3N1ZWRBdCI6IjIwMjYtMDEtMDFUMDA6MDA6MDAiLCJub25jZSI6ImZpeHR1cmVOb25jZV8wMTIzNDU2Nzg5Iiwid3JhcHBlZEtleSI6IldhRWRuTzVQYmxGMGZkelRsY2ZlOExpQzJSbEk2TVNwWjVSRzNudHVKME5JYmI1bU5mSXVYZC9Qc1N6NmJFbTdkM0tPTFhSb2lIQUppZTh3In0=\042,\042signature\042:\042Dh4m88LDX0ei8KnkQ+Fh/otGfOqLt2knXDObWBQ7S2mjCkk4tyKClugTMb50lHx+d416tN7esGkktrr67frVeUY8Dm2ohnqy1i+DcaAJLYvcwJvrr7r3PC+91wQm9RgkXZRN45Gw6pcKa5B/rm8jydWdUT+xV8jHWjcb5jpjq1mLylydj+fUnj1OdB6ZNgadg8Tj/fAukjIjL36Vf3BiKxpnGlyLBFPA9/Dakm6mi06u1Pdcv9c2H9hEwaobi5jGAYW+qMKbZVclFE7xe6bpbEBpmGd+/Md3ImX0sWNspaGoh6LPhI3iWC7Q97B0Txyk8VgVuy3HT+Lor94iCPp4gA==\042,\042libraryInfo\042:{\042version\042:\042server-1\042}}";
