#include "FileCheckReport.h"

#include "LicenseManager.h"
#include "OverviewOps.h"

#include <QFile>
#include <QRegularExpression>

namespace LicenseTool
{
	QString hardwareIdFromInput(const QString& text)
	{
		const QString t = text.trimmed();
		if (t.isEmpty())
			return QString();
		std::string hw, key;
		if (LicenseManager::HardwareId::parseLicenseRequest(t.toStdString(), hw, key))
		{
			wipeStd(key);
			return QString::fromStdString(hw);
		}
		static const QRegularExpression hex(QRegularExpression::anchoredPattern("[0-9a-fA-F]{64}"));
		return hex.match(t).hasMatch() ? t.toLower() : QString();
	}

	FileCheckReport checkLicenseFileAt(const ProjectDocument& doc, const QString& path, const QString& machine)
	{
		FileCheckReport r;
		QFile f(path);
		QByteArray bytes;
		if (f.open(QIODevice::ReadOnly))
			bytes = f.read(kMaxLicenseFile + 1);   // never more than the limit and one byte
		if (bytes.isEmpty() || bytes.size() > kMaxLicenseFile)
		{
			r.text = "The file cannot be read or is too large for a license (at most 256 KB).";
			return r;
		}
		r.readable = true;
		const QString hw = hardwareIdFromInput(machine);
		if (!machine.trimmed().isEmpty() && hw.isEmpty())
		{
			r.text = "The machine field holds neither a full hardware id (64 characters) nor a request code.";
			return r;
		}
		const FileCheck c = checkLicenseFile(doc, QString::fromUtf8(bytes));
		r.text = c.text;
		if (!c.loaded)
			return r;
		if (hw.isEmpty() && c.boundTo.endsWith(" PCs"))
		{
			// A seat list has no single machine: say so and offer the PCs of the record (the machine field takes one of them).
			r.text = "Bound to " + c.boundTo + " - choose a PC to check: enter its hardware id or request code in the machine field.";
			for (const LicenseRecord& l : doc.licenses)
				if (l.hash == c.matchedHash)
					for (const SeatPc& p : l.pcs)
						r.text += "\n  " + p.name + ": " + p.hardwareId;
			if (c.keyName.isEmpty())
				r.text += "\nSignature: not verified by the offline key or the server key of this project.";
			return r;
		}
		// With a machine given, the license is checked for that PC: the binding is compared on its own line as well.
		const FileCheck forMachine = hw.isEmpty() ? c : checkLicenseFile(doc, QString::fromUtf8(bytes), hw);
		r.valid = forMachine.result == LicenseManager::License::VerificationResult::valid;
		r.text = QString(r.valid ? "Valid: " : "Not valid: ") + forMachine.text;
		if (!c.keyName.isEmpty())
			r.text += "\nSignature: verified with the " + c.keyName + " of this project.";
		else
			r.text += "\nSignature: not verified by the offline key or the server key of this project.";
		if (!c.boundTo.isEmpty())
		{
			r.text += "\nBinding: bound to the machine " + c.boundTo + "...";
			if (!hw.isEmpty())
			{
				r.text += forMachine.result == LicenseManager::License::VerificationResult::wrongMachine ? ": the given machine does NOT match."
																										 : ": the given machine matches.";
			}
		}
		else
			r.text += "\nBinding: not bound to a machine.";
		if (c.matchedHash.isEmpty())
		{
			r.text += "\n\nNo license of this project has this license id.";
			return r;
		}
		for (const LicenseRecord& l : doc.licenses)
			if (l.hash == c.matchedHash)
				r.text += "\n\nThis file belongs to a license of this project: " + customerLabelOf(doc, l.customerId) +
						  (l.templateName.isEmpty() ? QString() : ", template " + l.templateName) + ".";
		return r;
	}
}
