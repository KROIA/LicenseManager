#include "RequestInfo.h"

#include "ProjectModel.h"

#include "LicenseManager.h"

namespace LicenseTool
{
	RequestInfo analyzeRequest(const QString& text)
	{
		RequestInfo info;
		if (text.isEmpty())
			return info;
		if (text.trimmed().isEmpty())
		{
			info.kind = RequestInfo::whitespaceOnly;
			return info;
		}
		std::string hw, key, tpmName, tpmDer;
		LicenseManager::HardwareId::RequestError err;
		if (!LicenseManager::HardwareId::parseLicenseRequest(text.toStdString(), hw, key, tpmName, tpmDer, &err))
		{
			info.kind = err == LicenseManager::HardwareId::RequestError::Checksum ? RequestInfo::typo : RequestInfo::invalid;
			return info;
		}
		info.hasTpmKey = !tpmDer.empty();
		info.kind = key.empty() ? RequestInfo::boundNoKey : RequestInfo::boundWrapped;
		info.hardwareIdPrefix = QString::fromStdString(hw).left(12);
		wipeStd(key);
		return info;
	}

	QString RequestInfo::text() const
	{
		const QString tpm = hasTpmKey ? " TPM key: yes." : " TPM key: no.";
		switch (kind)
		{
		case notBound: return "No request code entered.";
		case whitespaceOnly: return "Only spaces or line breaks entered: there is nothing to bind to.";
		case boundWrapped: return "Bound to hardware id " + hardwareIdPrefix + "... and the application key is wrapped for that PC." + tpm;
		case boundNoKey: return "Bound to hardware id " + hardwareIdPrefix + "..., no wrapped key (a bare hardware id carries no machine key)." + tpm;
		case typo: return "The request code contains a typo (checksum does not match). Ask the customer to copy it again.";
		case invalid: return "Invalid: this is not a request code or a hardware id.";
		}
		return QString();
	}
}
