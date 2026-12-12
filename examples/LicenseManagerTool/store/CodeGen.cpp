#include "CodeGen.h"
#include "ProjectOps.h"

#include <QCryptographicHash>
#include <QRegularExpression>
#include <QSet>
#include <QStringList>

#include <limits>

#include <openssl/bio.h>
#include <openssl/evp.h>
#include <openssl/pem.h>

namespace LicenseTool
{
	namespace
	{
		const char* const kKeywords[] = {
			"alignas", "alignof", "and", "and_eq", "asm", "auto", "bitand", "bitor", "bool", "break", "case", "catch",
			"char", "char16_t", "char32_t", "char8_t", "class", "co_await", "co_return", "co_yield", "compl", "concept",
			"const", "const_cast", "consteval", "constexpr", "constinit", "continue", "decltype", "default", "delete",
			"do", "double", "dynamic_cast", "else", "enum", "explicit", "export", "extern", "false", "float", "for",
			"friend", "goto", "if", "inline", "int", "long", "mutable", "namespace", "new", "noexcept", "not", "not_eq",
			"nullptr", "operator", "or", "or_eq", "private", "protected", "public", "register", "reinterpret_cast",
			"requires", "return", "short", "signed", "sizeof", "static", "static_assert", "static_cast", "struct",
			"switch", "template", "this", "thread_local", "throw", "true", "try", "typedef", "typeid", "typename",
			"union", "unsigned", "using", "virtual", "void", "volatile", "wchar_t", "while", "xor", "xor_eq",
			// names the generated header itself uses
			"std", "LicenseManager",
			// names that are macros on common platforms or headers
			"linux", "unix", "min", "max", "errno", "assert", "stdin", "stdout", "stderr", "offsetof", "interface", "small",
			"near", "far", "major", "minor"};

		bool isKeyword(const QString& s)
		{
			for (const char* k : kKeywords)
				if (s == QLatin1String(k))
					return true;
			return false;
		}

		// Functions of the generated header; a property must not take one of these names.
		const char* const kReserved[] = {"hardwareComponents", "hardwareSalt", "offlinePublicKey", "serverPublicKey",
										 "serverUrl", "makeLicenseRequest", "normalizeLicenseId", "isProductKey",
										 "makeServerConfig", "detail", "onlineComponents", "makeMachineId", "makeMachineKey",
										 "makeClockState", "checkLicenseFile", "checkOnline", "releaseStatus", "releaseSeat", "deriveSecret"};

		// Content of a C++ string literal (between the quotes) for UTF-8 bytes. Everything but plain
		// printable ASCII becomes an escape; '?' too, so no trigraph can form.
		QString escapeBytes(const QByteArray& bytes)
		{
			QString out;
			for (char ch : bytes)
			{
				const unsigned char c = static_cast<unsigned char>(ch);
				if (c == '"')
					out += "\\\"";
				else if (c == '\\')
					out += "\\\\";
				else if (c == '\n')
					out += "\\n";
				else if (c >= 0x20 && c < 0x7f && c != '?')
					out += QChar(c);
				else
					out += QString("\\%1").arg(c, 3, 8, QChar('0'));
			}
			return out;
		}

		// One literal, split after every line break (one source line per PEM line).
		QString literal(const QString& text, const QString& indent)
		{
			const QByteArray b = text.toUtf8();
			QList<QByteArray> parts;
			int start = 0;
			for (int i = 0; i < b.size(); ++i)
				if (b[i] == '\n')
				{
					parts << b.mid(start, i + 1 - start);
					start = i + 1;
				}
			if (start < b.size() || parts.isEmpty())
				parts << b.mid(start);
			QStringList lines;
			for (const QByteArray& p : parts)
				lines << "\"" + escapeBytes(p) + "\"";
			return lines.join("\n" + indent);
		}

		// A std::string expression for the text (explicit length when it holds a NUL).
		QString stringExpr(const QString& text)
		{
			const QString lit = literal(text, "\t\t\t");
			if (text.contains(QChar(0)))
				return QString("std::string(%1, %2)").arg(lit, QString::number(text.toUtf8().size()));
			return lit;
		}

		// Text for a '//' comment: one line, printable ASCII only, nothing that can continue the comment
		// onto the next line (backslash, trigraph "??/").
		QString commentText(const QString& text)
		{
			QString out;
			for (QChar c : text)
			{
				const ushort u = c.unicode();
				if (u == '\\')
					out += '/';
				else if (u >= 0x20 && u < 0x7f)
					out += c;
				else if (u < 0x20 || u == 0x7f || u == 0x85 || u == 0xa0 || u == 0x2028 || u == 0x2029)
					out += ' ';
				else
					out += '_';
			}
			while (out.contains("??"))
				out.replace("??", "? ?");
			return out.simplified();
		}

		QString commentTruncated(const QString& text, int max)
		{
			QString s = commentText(text);
			if (s.size() > max)
				s = s.left(max) + "...";
			return s;
		}

		bool isPublicKeyPem(const QString& pem)
		{
			const QByteArray b = pem.toUtf8();
			BIO* bio = BIO_new_mem_buf(b.constData(), b.size());
			if (!bio)
				return false;
			EVP_PKEY* key = PEM_read_bio_PUBKEY(bio, nullptr, nullptr, nullptr);
			BIO_free(bio);
			EVP_PKEY_free(key);
			return key != nullptr;
		}

		bool validPropertyType(const QString& t) { return t == "bool" || t == "int" || t == "text"; }

		QString hex32(quint32 v) { return QString("0x%1u").arg(v, 8, 16, QChar('0')); }

		// The clock group applies when licenses can have dates (time not off) or leases exist (online mode).
		bool clockApplies(const ProjectDocument& doc) { return doc.checks.clock && (doc.checks.time != "off" || doc.onlineMode); }

		// Registry key name part of the clock state: the salt reduced to letters, digits, '_' and '-'.
		QString registryKeyName(const ProjectDocument& doc)
		{
			QString slug;
			for (QChar c : doc.hardwareSalt)
				slug += (c.unicode() < 0x80 && (c.isLetterOrNumber() || c == '_' || c == '-')) ? c : QChar('_');
			if (slug.isEmpty())
				slug = "app";
			// the hash keeps apps apart whose salts reduce to the same slug (or are empty)
			const QByteArray h = QCryptographicHash::hash((doc.hardwareSalt + "|" + QString::number(doc.hardwareComponents)).toUtf8(), QCryptographicHash::Sha256).toHex().left(12);
			return slug.left(40) + "-" + QString::fromLatin1(h);
		}

		QString nsOf(const ProjectDocument& doc)
		{
			return isValidCppNamespace(doc.codegenNamespace) ? doc.codegenNamespace : QString("AppLicense");
		}

		QString headerOf(const ProjectDocument& doc)
		{
			return isValidHeaderName(doc.codegenFileName) ? doc.codegenFileName : QString("LicenseConfig.h");
		}

		QString encryptedFunction(const QString& comment, const QString& name, const QString& text)
		{
			return QString("\t// %1\n\tstatic inline std::string %2()\n\t{\n\t\tstatic constexpr auto encrypted = LicenseManager::EncryptedConstant::encrypt_string(\n\t\t\t%3);\n"
						   "\t\treturn LicenseManager::EncryptedConstant::decrypt_string(encrypted);\n\t}\n")
				.arg(comment, name, literal(text, "\t\t\t"));
		}
	}

	bool isValidCppNamespace(const QString& name)
	{
		static const QRegularExpression re(QRegularExpression::anchoredPattern("[A-Za-z][A-Za-z0-9_]{0,63}"));
		return re.match(name).hasMatch() && !name.contains("__") && !isKeyword(name);
	}

	bool isValidHeaderName(const QString& name)
	{
		static const QRegularExpression re(QRegularExpression::anchoredPattern("[A-Za-z0-9_][A-Za-z0-9_.-]{0,62}\\.(h|hpp)"));
		return re.match(name).hasMatch() && !name.contains("..");
	}

	QString propertyFunctionName(const QString& key)
	{
		QString out;
		bool first = true;
		for (const QString& seg : key.split(QRegularExpression("[._]"), Qt::SkipEmptyParts))
		{
			out += first ? seg : seg.left(1).toUpper() + seg.mid(1);
			first = false;
		}
		if (out.isEmpty())
			out = "property";
		// Depends on the key alone. The derived part has no '_', so "class_" cannot come from another key.
		return isKeyword(out) ? out + "_" : out;
	}

	static bool isReservedFunctionName(const QString& name)
	{
		for (const char* r : kReserved)
			if (name == QLatin1String(r))
				return true;
		return false;
	}

	QString propertyNameClash(const ProjectDocument& doc, const QString& key, const QString& exceptKey)
	{
		const QString name = propertyFunctionName(key);
		if (isReservedFunctionName(name))
			return QString("The generated function name '%1' is used by the generated code itself. Choose another key.").arg(name);
		for (const Property& p : doc.properties)
			if (p.key != exceptKey && p.key != key && propertyFunctionName(p.key) == name)
				return QString("The key gives the generated function name '%1', which the property '%2' has already. Choose another key.").arg(name, p.key);
		return QString();
	}

	QStringList clashingPropertyKeys(const ProjectDocument& doc)
	{
		QMap<QString, QStringList> byName;
		for (const Property& p : doc.properties)
			if (isValidPropertyKey(p.key) && validPropertyType(p.type) && !byName[propertyFunctionName(p.key)].contains(p.key))
				byName[propertyFunctionName(p.key)] << p.key;
		QStringList out;
		for (auto it = byName.constBegin(); it != byName.constEnd(); ++it)
			if (it.value().size() > 1 || isReservedFunctionName(it.key()))
				out << it.value();
		out.sort();
		return out;
	}

	QMap<QString, QString> propertyFunctionNames(const ProjectDocument& doc)
	{
		// Properties without a clash keep their derived name. Only keys of an old project that clash get a
		// numeric suffix (deterministic: key order), without a second '_'.
		QSet<QString> used;
		for (const char* r : kReserved)
			used.insert(r);
		QStringList keys;
		for (const Property& p : doc.properties)
			if (isValidPropertyKey(p.key) && validPropertyType(p.type))
				keys << p.key;
		keys.removeDuplicates();
		keys.sort();
		QMap<QString, QString> names;
		for (const QString& key : keys)
		{
			const QString base = propertyFunctionName(key);
			QString name = base;
			const QString sep = base.endsWith('_') ? QString() : QString("_");
			for (int n = 2; used.contains(name); ++n)
				name = base + sep + QString::number(n);
			used.insert(name);
			names.insert(key, name);
		}
		return names;
	}

	QJsonObject codeSettingsSnapshot(const ProjectDocument& doc)
	{
		const CheckProfile& c = doc.checks;
		QJsonObject o;
		o["time"] = c.time;
		o["binding"] = c.binding;
		o["tpmKey"] = c.tpmKey;
		o["clock"] = c.clock;
		o["clockRegistry"] = c.clockRegistry;
		o["tpmClock"] = c.tpmClock;
		o["onlineComponents"] = c.onlineComponents;
		o["hardwareComponents"] = doc.hardwareComponents;
		o["hardwareSalt"] = doc.hardwareSalt;
		o["onlineMode"] = doc.onlineMode;
		return o;
	}

	QString codeHashOf(const ProjectDocument& doc)
	{
		const QString header = generateLicenseConfig(doc);
		if (header.isEmpty() || !codegenProblems(doc).isEmpty())
			return QString();
		return QString::fromLatin1(QCryptographicHash::hash(header.toUtf8(), QCryptographicHash::Sha256).toHex());
	}

	bool recordCodeTaken(ProjectDocument& doc)
	{
		const QString hash = codeHashOf(doc);
		if (hash.isEmpty())
			return false;
		const QJsonObject settings = codeSettingsSnapshot(doc);
		if (hash == doc.codeHash && settings == doc.codeSettings)
			return false;
		doc.codeHash = hash;
		doc.codeSettings = settings;
		return true;
	}

	QStringList codegenProblems(const ProjectDocument& doc)
	{
		QStringList out;
		auto checkKey = [&out](const QString& pem, const QString& what) {
			if (pem.contains("PRIVATE KEY"))
				out << QString("The %1 public key holds a private key. Nothing is generated.").arg(what);
			else if (!isPublicKeyPem(pem))
				out << QString("The %1 public key is missing or not a valid public key.").arg(what);
		};
		if (doc.offlineMode)
			checkKey(doc.offlineKey.publicPem, "offline");
		if (doc.onlineMode)
		{
			checkKey(doc.serverKey.publicPem, "server");
			if (doc.serverUrl.trimmed().isEmpty())
				out << "Online mode is on but the server URL is empty (the server is not set up yet).";
		}
		const CheckProfile& c = doc.checks;
		if (c.binding != "off" && doc.hardwareComponents == 0)
			out << "Machine binding is on but no hardware components are selected.";
		if (doc.onlineMode && effectiveOnlineComponents(doc) == 0)
			out << "Online mode is on but no hardware components are selected for the machine identity.";
		if (c.tpmKey != "off" && c.binding == "off")
			out << "The TPM key needs machine binding, which is off.";
		if (c.tpmClock && !c.clock)
			out << "The TPM clock needs the clock check, which is off.";
		const QStringList clash = clashingPropertyKeys(doc);
		if (!clash.isEmpty())
			out << "These properties give the same generated function name (or one used by the generated code): " + clash.join(", ") + ". Rename one of them.";
		return out;
	}

	QString generateLicenseConfig(const ProjectDocument& doc)
	{
		if ((doc.offlineMode && doc.offlineKey.publicPem.contains("PRIVATE KEY")) || (doc.onlineMode && doc.serverKey.publicPem.contains("PRIVATE KEY")))
			return QString();   // never write a private key
		const QMap<QString, QString> names = propertyFunctionNames(doc);
		QStringList out;
		out << QString("// Generated by License Manager for the project \"%1\". Do not edit: changes are lost when the file is generated again.").arg(commentTruncated(doc.name, 80))
			<< "// Contains public data only: no private key, no application key, no license id."
			<< "#pragma once\n"
			<< "#include \"LicenseManager.h\"\n"
			<< "#include <cstdint>\n#include <string>\n"
			<< "namespace " + nsOf(doc) << "{";

		const CheckProfile& c = doc.checks;
		const bool bind = c.binding != "off";
		const bool tpm = c.tpmKey != "off";
		const bool both = doc.offlineMode && doc.onlineMode;
		const bool clock = clockApplies(doc);
		const QString VR = "LicenseManager::License::VerificationResult";
		QString body;
		body += QString("\t// Components and salt of the hardware id. Keep them as they are: changing them changes the hardware id of every customer machine.\n"
						"\tconstexpr std::uint32_t hardwareComponents = %1;\n"
						"\tinline std::string hardwareSalt()\n\t{\n\t\treturn %2;\n\t}\n\n")
					.arg(hex32(static_cast<quint32>(doc.hardwareComponents)), stringExpr(doc.hardwareSalt));
		if (doc.onlineMode)
			body += QString("\t// Components of the machine identity sent to the license server.\n\tconstexpr std::uint32_t onlineComponents = %1;\n\n").arg(hex32(effectiveOnlineComponents(doc)));
		if (doc.offlineMode)
			body += encryptedFunction("Public key (PEM) that verifies the offline license files.", "offlinePublicKey", doc.offlineKey.publicPem) + "\n";
		if (doc.onlineMode)
		{
			body += encryptedFunction("URL of the license server.", "serverUrl", doc.serverUrl) + "\n";
			body += encryptedFunction("Public key (PEM) that verifies the leases of the license server.", "serverPublicKey", doc.serverKey.publicPem) + "\n";
		}
		if (bind)
			body += "\t// Hardware id and machine key of this PC (from hardwareComponents and hardwareSalt).\n"
					"\tinline std::string makeMachineId()\n\t{\n\t\treturn LicenseManager::HardwareId::generate(hardwareComponents, hardwareSalt());\n\t}\n"
					"\tinline std::string makeMachineKey()\n\t{\n\t\treturn LicenseManager::HardwareId::generateMachineKey(hardwareComponents, hardwareSalt());\n\t}\n\n";
		if (bind || doc.onlineMode)
		{
			// Without offline components the request carries the online mask. A different online mask is added as the online hardware id (LM-53).
			const bool offlineMask = doc.hardwareComponents != 0;
			const bool addOnline = doc.onlineMode && offlineMask && effectiveOnlineComponents(doc) != static_cast<quint32>(doc.hardwareComponents);
			body += QString("\t// Request code of this machine; the customer sends it to get a license bound to the machine%1. \"\" if no hardware component is available.\n"
							"\tinline std::string makeLicenseRequest()\n\t{\n\t\treturn LicenseManager::HardwareId::%2(%3, hardwareSalt()%4);\n\t}\n\n")
						.arg(tpm && bind ? " (with a TPM key; without a TPM the code has no TPM key)" : QString(), tpm && bind ? "makeLicenseRequestTpm" : "makeLicenseRequest",
							 offlineMask ? "hardwareComponents" : "onlineComponents", addOnline ? ", onlineComponents" : "");
		}
		body += "\t// Typed product key (with or without dashes, any case) -> license id. Other text is returned unchanged.\n"
				"\tinline std::string normalizeLicenseId(const std::string& text)\n\t{\n\t\treturn LicenseManager::License::normalizeLicenseId(text);\n\t}\n\n"
				"\t// True when the text is a product key.\n"
				"\tinline bool isProductKey(const std::string& text)\n\t{\n\t\treturn LicenseManager::License::isProductKey(text);\n\t}\n";
		if (clock)
		{
			body += "\n\t// Clock rollback protection: where the state is stored (clockStatePath) and how it is authenticated.\n"
					"\tstatic inline LicenseManager::AntiTamper::ClockState makeClockState(const std::string& clockStatePath)\n\t{\n"
					"\t\tLicenseManager::AntiTamper::ClockState state;\n"
					"\t\tstate.filePath = clockStatePath;\n"
					"\t\tstate.key = LicenseManager::HardwareId::generateMachineKey(hardwareComponents, hardwareSalt());\n"
					"\t\tif (state.key.empty())\n\t\t\tstate.key = hardwareSalt();\n";
			if (c.clockRegistry)
				body += QString("\t\tstate.registryPath = \"%1\";\n").arg(escapeBytes(QByteArray("Software\\LicenseManager\\") + registryKeyName(doc).toUtf8()));
			if (c.tpmClock)
				body += "\t\tstate.useTpmClock = true;\n";
			body += "\t\treturn state;\n\t}\n";
		}
		if (doc.offlineMode)
		{
			QStringList required;
			if (c.binding == "required")
				required << "bound to a machine";
			if (c.time == "required")
				required << "an end date";
			if (c.tpmKey == "required")
				required << "a TPM key";
			body += QString("\n\t// Loads and checks the offline license file%1.%2\n"
							"\tstatic inline %3 checkLicenseFile(const std::string& path, LicenseManager::License& license%4)\n\t{\n"
							"\t\tif (!license.loadFromFile(path))\n\t\t\treturn %3::malformed;\n"
							"\t\tconst %3 result = license.check(offlinePublicKey(), %5%6);\n"
							"\t\tif (result != %3::valid)\n\t\t\treturn result;\n")
						.arg(clock ? " with the clock check" : QString(),
							 required.isEmpty() ? QString() : " The license must also be: " + required.join(", ") + ".",
							 VR, clock ? ", const std::string& clockStatePath" : QString(),
							 bind ? "makeMachineId()" : "std::string()", clock ? ", makeClockState(clockStatePath)" : QString());
			if (c.binding == "required")
				body += QString("\t\tif (!license.isNodeLocked())\n\t\t\treturn %1::wrongMachine;\n").arg(VR);
			if (c.time == "required")
				body += QString("\t\tif (license.getValidUntil().empty())\n\t\t\treturn %1::malformed;\n").arg(VR);
			if (c.tpmKey == "required")
				body += QString("\t\tif (license.getTpmPolicy() != LicenseManager::License::TpmPolicy::required)\n\t\t\treturn %1::tpmRequired;\n").arg(VR);
			body += "\t\treturn result;\n\t}\n";
		}
		if (doc.onlineMode)
		{
			body += "\n\t// Settings for LicenseServer::checkLease. licenseId: the normalized product key. The paths are where the lease and the clock state are stored"
					+ QString(clock ? ".\n" : " (the clock state is not used: the clock check is off).\n") +
					"\t// noLog: the user's privacy setting; true asks the server not to store this PC's hardware id in its request log (the seat still uses it).\n" +
					"\tstatic inline LicenseManager::LicenseServer::Config makeServerConfig(const std::string& licenseId, const std::string& leaseFilePath, const std::string&" + QString(clock ? " clockStatePath" : " /*clockStatePath*/") + ", bool noLog = false)\n\t{\n"
					"\t\tLicenseManager::LicenseServer::Config config;\n"
					"\t\tconfig.serverUrl = serverUrl();\n"
					"\t\tconfig.licenseId = licenseId;\n"
					"\t\tconfig.publicKey = serverPublicKey();\n"
					"\t\tconfig.hardwareId = LicenseManager::HardwareId::generate(onlineComponents, hardwareSalt());\n"
					"\t\tconfig.machineKey = LicenseManager::HardwareId::generateMachineKey(onlineComponents, hardwareSalt());\n"
					"\t\tconfig.leaseFilePath = leaseFilePath;\n"
					"\t\tconfig.noLog = noLog;\n"
					+ QString(clock ? "\t\tconfig.clockState = makeClockState(clockStatePath);\n" : "") +
					"\t\treturn config;\n\t}\n"
					"\n\t// Checks the online license (product key typed by the user): loads the cached lease, renews it at the server when needed.\n"
					"\tstatic inline " + VR + " checkOnline(const std::string& licenseId, const std::string& leaseFilePath, const std::string& clockStatePath,\n"
					"\t\tLicenseManager::License& lease, LicenseManager::LicenseServer::Result* serverResult = nullptr, bool noLog = false)\n\t{\n"
					"\t\treturn LicenseManager::LicenseServer::checkLease(makeServerConfig(normalizeLicenseId(licenseId), leaseFilePath, clockStatePath, noLog), lease, serverResult);\n\t}\n"
					"\n\t// Optional: how many seat releases are left (nothing is released). Show it next to a \"Release this PC\" button.\n"
					"\tstatic inline LicenseManager::LicenseServer::Result releaseStatus(const std::string& licenseId, const std::string& leaseFilePath, const std::string& clockStatePath,\n"
					"\t\tLicenseManager::LicenseServer::ReleaseInfo& info, bool noLog = false)\n\t{\n"
					"\t\treturn LicenseManager::LicenseServer::releaseStatus(makeServerConfig(normalizeLicenseId(licenseId), leaseFilePath, clockStatePath, noLog), info);\n\t}\n"
					"\n\t// Optional: frees this PC's seat at the server (limited per 30 days: LicenseServer::Result::tooManyReleases) and deletes the cached lease on success.\n"
					"\tstatic inline LicenseManager::LicenseServer::Result releaseSeat(const std::string& licenseId, const std::string& leaseFilePath, const std::string& clockStatePath,\n"
					"\t\tLicenseManager::LicenseServer::ReleaseInfo* info = nullptr, bool noLog = false)\n\t{\n"
					"\t\treturn LicenseManager::LicenseServer::release(makeServerConfig(normalizeLicenseId(licenseId), leaseFilePath, clockStatePath, noLog), info);\n\t}\n";
		}
		if (bind)
		{
			body += "\n\t// Secret derived from the license and this machine's application key, as a key for something the application needs (patching a check out then\n"
					"\t// does not give the right value). \"\" unless the signature verifies and this machine can unwrap the application key; unbound licenses always give \"\".\n"
					"\t// Expiry, revocation and the clock are NOT part of it: call " + QString(both ? "checkLicenseFile / checkOnline" : doc.offlineMode ? "checkLicenseFile" : "checkOnline") + " first and use the secret only when that returns valid.\n"
					"\tstatic inline std::string deriveSecret(const LicenseManager::License& license, const std::string& context)\n\t{\n";
			if (both)
				body += "\t\tstd::string secret = license.deriveSecret(offlinePublicKey(), makeMachineKey(), context);\n"
						"\t\tif (secret.empty())\n\t\t\tsecret = license.deriveSecret(serverPublicKey(), LicenseManager::HardwareId::generateMachineKey(onlineComponents, hardwareSalt()), context);\n"
						"\t\treturn secret;\n";
			else if (doc.offlineMode)
				body += "\t\treturn license.deriveSecret(offlinePublicKey(), makeMachineKey(), context);\n";
			else
				body += "\t\treturn license.deriveSecret(serverPublicKey(), LicenseManager::HardwareId::generateMachineKey(onlineComponents, hardwareSalt()), context);\n";
			body += "\t}\n";
		}

		if (!names.isEmpty())
			body += "\n\t// --- License properties ---\n";
		QMap<QString, const Property*> byKey;
		for (const Property& p : doc.properties)
			if (names.contains(p.key) && !byKey.contains(p.key))
				byKey.insert(p.key, &p);
		for (auto it = byKey.constBegin(); it != byKey.constEnd(); ++it)
		{
			const Property& p = *it.value();
			QString what = commentTruncated(p.label.isEmpty() ? p.key : p.label, 120);
			const QString desc = commentTruncated(p.description, 400);
			if (!desc.isEmpty())
				what += ": " + desc;
			QString type, dflt, shown, call;
			if (p.type == "bool")
			{
				type = "bool";
				dflt = "false";
				shown = dflt;
				call = "getBoolProperty";
			}
			else if (p.type == "int")
			{
				type = "long long";
				dflt = "0";
				shown = "0";
				call = "getIntProperty";
			}
			else
			{
				type = "std::string";
				dflt = "std::string()";
				shown = "\"\"";
				call = "getTextProperty";
			}
			body += QString("\n\t// %1\n\t// Property \"%2\"; a license without it reads as %3 (the editor default only prefills new licenses).%4\n").arg(what, p.key, shown, p.retired ? " Retired." : "");
			body += QString("\t%1inline %2 %3(const LicenseManager::License& license)\n\t{\n\t\treturn license.%4(\"%5\", %6);\n\t}\n")
						.arg(p.retired ? "[[deprecated(\"retired license property\")]] " : "", type, names.value(it.key()), call, it.key(), dflt);
		}
		out << body.trimmed().prepend("\t") << "}\n";
		return out.join("\n");
	}

	QString generateUsageExample(const ProjectDocument& doc)
	{
		const QString ns = nsOf(doc);
		const QMap<QString, QString> names = propertyFunctionNames(doc);
		QStringList l;
		l << "#include \"" + headerOf(doc) + "\"\n";
		QString firstFn;
		for (const Property& p : doc.properties)
			if (!p.retired && names.contains(p.key))
			{
				firstFn = names.value(p.key);
				break;
			}
		const QString verify = "LicenseManager::License::VerificationResult::valid";
		const bool clock = clockApplies(doc);
		if (doc.offlineMode)
		{
			l << "// Offline license file"
			  << "LicenseManager::License license;"
			  << QString("auto result = %1::checkLicenseFile(\"license.lic\", license%2);").arg(ns, clock ? ", clockStatePath" : "")
			  << "if (result == " + verify + ")"
			  << "{";
			if (!firstFn.isEmpty())
				l << QString("	auto value = %1::%2(license);").arg(ns, firstFn);
			else
				l << "	// read properties with the functions of " + ns + "::";
			if (doc.checks.binding != "off")
				l << QString("	std::string secret = %1::deriveSecret(license, \"my-feature\");   // only after the check above returned valid; \"\" for an unbound license").arg(ns);
			l << "}\n";
			if (doc.checks.binding != "off")
				l << "// Request code for a license bound to this machine"
				  << QString("std::string request = %1::makeLicenseRequest();\n").arg(ns);
		}
		if (doc.onlineMode)
		{
			l << "// Online license (product key typed by the user)"
			  << "LicenseManager::License lease;"
			  << QString("if (%1::checkOnline(typedKey, leaseFilePath, clockStatePath, lease) == %2)").arg(ns, verify)
			  << "{";
			if (!firstFn.isEmpty())
				l << QString("	auto value = %1::%2(lease);").arg(ns, firstFn);
			l << "}";
		}
		return l.join("\n").trimmed() + "\n";
	}
}
