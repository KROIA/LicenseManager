#pragma once

#include "LicenseManager.h"
#include <QByteArray>
#include <QCryptographicHash>
#include <openssl/evp.h>
#include <openssl/rsa.h>
#include <openssl/x509.h>
#include <string>

// Builds an LMREQ2 request code the way HardwareId::makeLicenseRequestTpm does, but with a software
// RSA-2048 key instead of a TPM key (the vendor side only needs OpenSSL, so no TPM is needed in tests).
namespace TpmRequestCode
{
	inline std::string b64url(const std::string& s)
	{
		const QByteArray b = QByteArray::fromRawData(s.data(), static_cast<int>(s.size()))
								 .toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
		return std::string(b.constData(), static_cast<size_t>(b.size()));
	}

	// DER SubjectPublicKeyInfo of a throw-away RSA-2048 key (generated once per run).
	inline const std::string& testKeyDer()
	{
		static const std::string der = [] {
			EVP_PKEY* k = EVP_RSA_gen(2048);
			unsigned char* b = nullptr;
			const int n = i2d_PUBKEY(k, &b);
			std::string r = n > 0 ? std::string(reinterpret_cast<char*>(b), static_cast<size_t>(n)) : std::string();
			OPENSSL_free(b);
			EVP_PKEY_free(k);
			return r;
		}();
		return der;
	}

	inline std::string make(std::uint32_t components, const std::string& salt, const std::string& keyName = "LMTest-request")
	{
		const std::string code = "LMREQ2:" + b64url("{\"h\":\"" + LicenseManager::HardwareId::generate(components, salt) + "\",\"k\":\"" +
													 LicenseManager::HardwareId::generateMachineKey(components, salt) + "\",\"n\":\"" + keyName +
													 "\",\"t\":\"" + b64url(testKeyDer()) + "\",\"m\":" + std::to_string(components) + "}");
		const std::string m = "LMREQCHK1\x1e" + code;
		const QByteArray d = QCryptographicHash::hash(QByteArray(m.data(), static_cast<int>(m.size())), QCryptographicHash::Sha256).toHex();
		return code + "." + std::string(d.constData(), 8);
	}
}
