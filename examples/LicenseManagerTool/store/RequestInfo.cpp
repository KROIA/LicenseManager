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
		std::string hw, key;
		if (!LicenseManager::HardwareId::parseLicenseRequest(text.toStdString(), hw, key))
		{
			info.kind = RequestInfo::invalid;
			return info;
		}
		info.kind = key.empty() ? RequestInfo::boundNoKey : RequestInfo::boundWrapped;
		info.hardwareIdPrefix = QString::fromStdString(hw).left(12);
		wipeStd(key);
		return info;
	}

	QString RequestInfo::text() const
	{
		switch (kind)
		{
		case notBound: return "No request code entered.";
		case whitespaceOnly: return "Only spaces or line breaks entered: there is nothing to bind to.";
		case boundWrapped: return "Bound to hardware id " + hardwareIdPrefix + "... and the application key is wrapped for that PC.";
		case boundNoKey: return "Bound to hardware id " + hardwareIdPrefix + "..., no wrapped key (a bare hardware id carries no machine key).";
		case invalid: return "Invalid: this is not a request code or a hardware id.";
		}
		return QString();
	}
}
