#include "ProjectOps.h"
#include "CodeGen.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QRegularExpression>
#include <QSet>
#include <QUuid>

namespace LicenseTool
{
	namespace
	{
		using LicenseManager::License;
		using LicenseManager::HardwareId;

		const int kMaxLabel = 100;
		const int kMaxDescription = 1000;
		const int kMaxTemplateName = 80;
		const int kMaxCustomerField = 256;
		const int kMaxCustomerNotes = 4000;

		bool fail(QString* error, const QString& message)
		{
			if (error)
				*error = message;
			return false;
		}

		QString sha256Hex(const QByteArray& data)
		{
			return QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex());
		}

		// Unix seconds of a date or date-time (UTC), via the library's strict parser.
		bool parseTime(const QString& iso, qint64& out, bool endOfDay = false)
		{
			std::int64_t v = 0;
			if (!License::isoToUnix(iso.toStdString(), v, endOfDay))
				return false;
			out = v;
			return true;
		}

		// A date-only end means "valid through that day (UTC)": the library reads a bare date as
		// 00:00 of that day, so the tool writes 23:59:59 (the check allows exactly that second).
		QString endOfDay(const QString& until)
		{
			static const QRegularExpression dateOnly(QRegularExpression::anchoredPattern("[0-9]{4}-[0-9]{2}-[0-9]{2}"));
			return dateOnly.match(until).hasMatch() ? until + "T23:59:59" : until;
		}

		bool validateNotExpired(const QString& until, QString* error)
		{
			qint64 u = 0;
			if (!until.isEmpty() && parseTime(until, u, true) && u <= QDateTime::currentSecsSinceEpoch())
				return fail(error, "The license would already be expired: the end of the validity is in the past");
			return true;
		}

		bool validateValidity(const QString& from, const QString& until, QString* error)
		{
			qint64 f = 0, u = 0;
			if (!from.isEmpty() && !parseTime(from, f))
				return fail(error, "The start of the validity is not a date (YYYY-MM-DD or YYYY-MM-DDTHH:MM:SS)");
			if (!until.isEmpty() && !parseTime(until, u, true))
				return fail(error, "The end of the validity is not a date (YYYY-MM-DD or YYYY-MM-DDTHH:MM:SS)");
			if (!from.isEmpty() && !until.isEmpty() && f >= u)
				return fail(error, "The validity ends before it starts");
			return true;
		}

		int propertyIndex(const ProjectDocument& doc, const QString& key)
		{
			for (int i = 0; i < doc.properties.size(); ++i)
				if (doc.properties[i].key == key)
					return i;
			return -1;
		}

		int licenseIndex(const ProjectDocument& doc, const QString& hash)
		{
			for (int i = 0; i < doc.licenses.size(); ++i)
				if (doc.licenses[i].hash == hash)
					return i;
			return -1;
		}

		bool validateDefinition(const Property& p, QString* error)
		{
			if (!isValidPropertyKey(p.key))
				return fail(error, "The key must match [a-z][a-z0-9_.]{0,39}");
			if (isReservedPropertyKey(p.key))
				return fail(error, "The prefix 'lm.' is reserved");
			if (p.type != "bool" && p.type != "int" && p.type != "text")
				return fail(error, "The type must be bool, int or text");
			if (p.label.size() > kMaxLabel || p.description.size() > kMaxDescription)
				return fail(error, "Label or description is too long");
			QString why;
			if (!validatePropertyValue(p, p.defaultValue, &why))
				return fail(error, "The default is not valid: " + why);
			return true;
		}

		bool validateTemplate(const ProjectDocument& doc, const Template& t, QString* error)
		{
			if (t.name.trimmed().isEmpty() || t.name.size() > kMaxTemplateName)
				return fail(error, "A template needs a name of up to 80 characters");
			if (t.kind != "offline" && t.kind != "online")
				return fail(error, "The kind must be offline or online");
			if (t.seats < 0 || t.seats > 1000000 || (t.kind == "online" && t.seats < 1))
				return fail(error, "The number of seats is not valid");
			if (t.validDays < 0 || t.validDays > 36500)
				return fail(error, "The validity period is not valid");
			return validateValues(doc, t.values, error);
		}

		int templateIndex(const ProjectDocument& doc, const QString& name)
		{
			for (int i = 0; i < doc.templates.size(); ++i)
				if (doc.templates[i].name.compare(name, Qt::CaseInsensitive) == 0)
					return i;
			return -1;
		}

		bool validateCustomer(const Customer& c, QString* error)
		{
			if (c.name.trimmed().isEmpty() && c.company.trimmed().isEmpty())
				return fail(error, "A customer needs a name or a company");
			for (const QString* f : { &c.name, &c.company, &c.email, &c.orderRef })
				if (f->size() > kMaxCustomerField)
					return fail(error, "A customer field is too long (256 characters at most)");
			if (c.notes.size() > kMaxCustomerNotes)
				return fail(error, "The notes are too long (4000 characters at most)");
			return true;
		}

		// Public key of the offline key pair (derived from the private key if the document lacks it).
		std::string offlinePublicKey(const ProjectDocument& doc)
		{
			if (!doc.offlineKey.publicPem.isEmpty())
				return doc.offlineKey.publicPem.toStdString();
			std::string priv = doc.offlineKey.privatePem.toStdString();
			std::string pub = priv.empty() ? std::string() : License::getPublicKeyFromPrivateKey(priv);
			wipeStd(priv);
			return pub;
		}
	}

	QString currentIsoUtc()
	{
		return QDateTime::currentDateTimeUtc().toString("yyyy-MM-ddTHH:mm:ss");
	}

	void appendHistory(LicenseRecord& record, const QString& action, const QString& detail)
	{
		record.history.append({ currentIsoUtc(), action, detail });
	}

	// ---- Properties -------------------------------------------------------------

	bool isReservedPropertyKey(const QString& key)
	{
		return key.startsWith("lm.");
	}

	bool validatePropertyValue(const Property& property, const QString& value, QString* error)
	{
		if (property.type == "bool")
			return (value == "0" || value == "1") ? true : fail(error, "A bool value is 0 or 1");
		if (property.type == "int")
		{
			static const QRegularExpression re(QRegularExpression::anchoredPattern("-?[0-9]+"));
			bool ok = false;
			if (re.match(value).hasMatch())
				value.toLongLong(&ok);   // overflow of 64 bit
			return ok ? true : fail(error, "An int value is a decimal number of up to 64 bit");
		}
		if (property.type == "text")
			return value.size() <= kMaxTextValue ? true : fail(error, "A text value has at most 256 characters");
		return fail(error, "Unknown property type");
	}

	bool isEnabledValue(const Property& property, const QString& value)
	{
		if (property.type == "bool")
			return value != "0";   // an invalid value is not ours to drop: validateValues refuses it
		if (property.type == "int")
		{
			if (value.isEmpty())
				return false;
			bool ok = false;
			const qlonglong n = value.toLongLong(&ok);
			return !ok || n != 0;   // an unparsable value is not ours to drop: validateValues refuses it
		}
		return !value.isEmpty();
	}

	QMap<QString, QString> enabledValues(const ProjectDocument& doc, const QMap<QString, QString>& values)
	{
		QMap<QString, QString> out;
		for (auto it = values.begin(); it != values.end(); ++it)
		{
			const int i = propertyIndex(doc, it.key());
			if (i < 0 || isEnabledValue(doc.properties[i], it.value()))
				out.insert(it.key(), it.value());
		}
		return out;
	}

	bool validateValues(const ProjectDocument& doc, const QMap<QString, QString>& values, QString* error)
	{
		for (auto it = values.begin(); it != values.end(); ++it)
		{
			int i = propertyIndex(doc, it.key());
			if (i < 0)
				return fail(error, QString("'%1' is not a property of this project").arg(it.key()));
			QString why;
			if (!validatePropertyValue(doc.properties[i], it.value(), &why))
				return fail(error, QString("'%1': %2").arg(it.key(), why));
		}
		return true;
	}

	bool propertyUsedByLicense(const ProjectDocument& doc, const QString& key)
	{
		for (const LicenseRecord& l : doc.licenses)
			if (l.values.contains(key))
				return true;
		return false;
	}

	QStringList propertyWarnings(const Property* before, const Property& after)
	{
		QStringList w;
		if (before && before->defaultValue != after.defaultValue)
			w << "A changed default affects applications built after the code was generated again.";
		if (after.type == "bool" && after.defaultValue == "1")
			w << "This feature is on by default, so every license without the property has it. A paid feature should default to off (0).";
		return w;
	}

	bool addProperty(ProjectDocument& doc, Property property, QString* error)
	{
		if (!validateDefinition(property, error))
			return false;
		if (doc.properties.size() >= kMaxProperties)
			return fail(error, "A project holds at most 64 properties");
		if (propertyIndex(doc, property.key) >= 0)
			return fail(error, "A property with this key exists already");
		const QString clash = propertyNameClash(doc, property.key);
		if (!clash.isEmpty())
			return fail(error, clash);
		property.addedAt = currentIsoUtc();
		property.retired = false;
		doc.properties.append(property);
		return true;
	}

	bool changeProperty(ProjectDocument& doc, QString key, const Property& changedIn, QString* error)
	{
		const Property changed = changedIn;   // may alias an element of doc.properties
		int i = propertyIndex(doc, key);
		if (i < 0)
			return fail(error, "No such property");
		if (!validateDefinition(changed, error))
			return false;
		const Property old = doc.properties[i];
		const bool keyChanged = changed.key != old.key, typeChanged = changed.type != old.type;
		if (!doc.licenses.isEmpty() && (keyChanged || typeChanged))
			return fail(error, "Key and type cannot change once a license exists");
		if (keyChanged && propertyIndex(doc, changed.key) >= 0)
			return fail(error, "A property with this key exists already");
		if (keyChanged)
		{
			const QString clash = propertyNameClash(doc, changed.key, key);
			if (!clash.isEmpty())
				return fail(error, clash);
		}

		Property updated = changed;
		updated.addedAt = old.addedAt;
		doc.properties[i] = updated;
		if (typeChanged)
		{
			// Template values were valid for the old type: keep only those that still are.
			for (Template& t : doc.templates)
				for (auto it = t.values.begin(); it != t.values.end();)
					if (it.key() == key && !validatePropertyValue(updated, it.value()))
						it = t.values.erase(it);
					else
						++it;
		}
		if (keyChanged)
			for (Template& t : doc.templates)
				if (t.values.contains(key))
				{
					const QString v = t.values.take(key);
					t.values[changed.key] = v;
				}
		return true;
	}

	bool setPropertyRetired(ProjectDocument& doc, QString key, bool retired, QString* error)
	{
		int i = propertyIndex(doc, key);
		if (i < 0)
			return fail(error, "No such property");
		doc.properties[i].retired = retired;
		return true;
	}

	bool deleteProperty(ProjectDocument& doc, QString key, QString* error)
	{
		int i = propertyIndex(doc, key);
		if (i < 0)
			return fail(error, "No such property");
		if (propertyUsedByLicense(doc, key))
			return fail(error, "A license uses this property: retire it instead of deleting it");
		doc.properties.removeAt(i);
		for (Template& t : doc.templates)
			t.values.remove(key);
		return true;
	}

	// ---- Templates --------------------------------------------------------------

	bool addTemplate(ProjectDocument& doc, const Template& tpl, QString* error)
	{
		if (!validateTemplate(doc, tpl, error))
			return false;
		if (templateIndex(doc, tpl.name) >= 0)
			return fail(error, "A template with this name exists already");
		doc.templates.append(tpl);
		doc.templates.last().values = enabledValues(doc, tpl.values);
		return true;
	}

	bool changeTemplate(ProjectDocument& doc, QString name, const Template& tpl, QString* error)
	{
		int i = templateIndex(doc, name);
		if (i < 0)
			return fail(error, "No such template");
		if (!validateTemplate(doc, tpl, error))
			return false;
		int other = templateIndex(doc, tpl.name);
		if (other >= 0 && other != i)
			return fail(error, "A template with this name exists already");
		doc.templates[i] = tpl;   // existing licenses keep their copy of the values
		doc.templates[i].values = enabledValues(doc, tpl.values);
		return true;
	}

	bool deleteTemplate(ProjectDocument& doc, QString name, QString* error)
	{
		int i = templateIndex(doc, name);
		if (i < 0)
			return fail(error, "No such template");
		doc.templates.removeAt(i);
		return true;
	}

	bool draftFromTemplate(const ProjectDocument& doc, const QString& templateName, LicenseDraft& out,
						   QString* error, const QString& nowIso)
	{
		int i = templateIndex(doc, templateName);
		if (i < 0)
			return fail(error, "No such template");
		const Template& t = doc.templates[i];
		LicenseDraft d;
		d.kind = t.kind;
		d.templateName = t.name;
		// A retired property is off for new licenses: the template keeps its value (back when un-retired) but does not pass it on.
		for (auto it = t.values.begin(); it != t.values.end(); ++it)
		{
			const int p = propertyIndex(doc, it.key());
			if (p >= 0 && !doc.properties[p].retired)
				d.values.insert(it.key(), it.value());
		}
		d.seats = t.seats;
		if (t.validDays > 0)
		{
			qint64 now = 0;
			if (!parseTime(nowIso.isEmpty() ? currentIsoUtc() : nowIso, now))
				return fail(error, "The time is not valid");
			d.validUntil = QDateTime::fromSecsSinceEpoch(now + static_cast<qint64>(t.validDays) * 86400, Qt::UTC)
							   .toString("yyyy-MM-dd") + "T23:59:59";
		}
		out = d;
		return true;
	}

	// ---- Customers --------------------------------------------------------------

	QString addCustomer(ProjectDocument& doc, Customer customer, QString* error)
	{
		if (!validateCustomer(customer, error))
			return QString();
		customer.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
		customer.created = currentIsoUtc();
		doc.customers.append(customer);
		return customer.id;
	}

	bool changeCustomer(ProjectDocument& doc, QString id, const Customer& customer, QString* error)
	{
		for (Customer& c : doc.customers)
			if (c.id == id)
			{
				if (!validateCustomer(customer, error))
					return false;
				Customer updated = customer;
				updated.id = c.id;
				updated.created = c.created;
				c = updated;
				return true;
			}
		return fail(error, "No such customer");
	}

	bool deleteCustomer(ProjectDocument& doc, QString id, QString* error)
	{
		for (const LicenseRecord& l : doc.licenses)
			if (l.customerId == id)
				return fail(error, "The customer has licenses and cannot be deleted");
		for (int i = 0; i < doc.customers.size(); ++i)
			if (doc.customers[i].id == id)
			{
				doc.customers.removeAt(i);
				return true;
			}
		return fail(error, "No such customer");
	}

	SearchResult searchProject(const ProjectDocument& doc, const QString& rawText)
	{
		SearchResult r;
		const QString text = rawText.trimmed();
		if (text.isEmpty())
			return r;

		QString key = text.toUpper();
		key.remove(QRegularExpression("[-\\s]"));
		static const QRegularExpression hexPrefix(QRegularExpression::anchoredPattern("[0-9a-f]{8,64}"));
		const bool isHex = hexPrefix.match(text.toLower()).hasMatch();
		std::string requestHw, requestKey;
		const bool isRequest = HardwareId::parseLicenseRequest(text.toStdString(), requestHw, requestKey);
		wipeStd(requestKey);
		const QString requestHardware = QString::fromStdString(requestHw);

		QSet<QString> customers;
		for (const Customer& c : doc.customers)
			for (const QString& f : { c.name, c.company, c.email, c.orderRef, c.notes })
				if (f.contains(text, Qt::CaseInsensitive))
				{
					customers.insert(c.id);
					break;
				}

		for (const LicenseRecord& l : doc.licenses)
		{
			bool match = customers.contains(l.customerId) && !l.customerId.isEmpty();
			match = match || (key.size() >= 4 && l.licenseId.contains(key));
			match = match || (isHex && (l.hash.startsWith(text.toLower()) || (!l.hardwareId.isEmpty() && l.hardwareId.startsWith(text.toLower()))));
			match = match || (isRequest && !l.hardwareId.isEmpty() && l.hardwareId == requestHardware);
			for (const SeatPc& p : l.pcs)
				match = match || p.name.contains(text, Qt::CaseInsensitive) || (isHex && p.hardwareId.startsWith(text.toLower())) ||
						(isRequest && p.hardwareId == requestHardware);
			if (match)
				r.licenseHashes << l.hash;
		}
		for (const Customer& c : doc.customers)
			if (customers.contains(c.id))
				r.customerIds << c.id;
		return r;
	}

	// ---- Offline licenses -------------------------------------------------------

	bool ensureAppKey(ProjectDocument& doc)
	{
		if (!doc.appKeyHex.isEmpty())
			return true;
		std::string app = License::generateAppKey();
		doc.appKeyHex = QString::fromStdString(app);
		wipeStd(app);
		return !doc.appKeyHex.isEmpty();
	}

	namespace
	{
		QStringList changedKeys(const QMap<QString, QString>& a, const QMap<QString, QString>& b)
		{
			QSet<QString> keys;
			for (auto it = a.begin(); it != a.end(); ++it)
				if (!b.contains(it.key()) || b[it.key()] != it.value())
					keys.insert(it.key());
			for (auto it = b.begin(); it != b.end(); ++it)
				if (!a.contains(it.key()))
					keys.insert(it.key());
			QStringList l = keys.values();
			l.sort();
			return l;
		}

		std::map<std::string, std::string> toStdMap(const QMap<QString, QString>& m)
		{
			std::map<std::string, std::string> out;
			for (auto it = m.begin(); it != m.end(); ++it)
				out[it.key().toStdString()] = it.value().toStdString();
			return out;
		}

		IssueResult issueFail(const QString& message)
		{
			IssueResult r;
			r.error = message;
			return r;
		}

		bool signWithProjectKey(const ProjectDocument& doc, License& lic)
		{
			std::string priv = doc.offlineKey.privatePem.toStdString();
			bool ok = !priv.empty() && lic.signLicense(priv);
			wipeStd(priv);
			return ok && lic.isVerified(offlinePublicKey(doc));
		}
	}

	namespace
	{
		struct WipeOnExit
		{
			std::string& s;
			~WipeOnExit() { wipeStd(s); }
		};
	}

	namespace
	{
		struct ParsedPc
		{
			QString name, hardwareId;
			std::string machineKey;   // "" for a bare hardware id or a kept PC
			bool kept = false;
		};
		struct ParsedPcs
		{
			QList<ParsedPc> list;
			~ParsedPcs()
			{
				for (ParsedPc& p : list)
					wipeStd(p.machineKey);
			}
		};

		bool validPcName(const QString& name) { return !name.isEmpty() && name.size() <= 64; }

		bool recordBound(const LicenseRecord& rec) { return !rec.hardwareId.isEmpty() || !rec.pcs.isEmpty(); }

		// Parses and checks a PC list; the message names the PC. existing: PCs a kept PC (no request text) may refer to.
		QString parsePcRequests(const ProjectDocument& doc, const QList<PcRequest>& requests, const QList<SeatPc>& existing, ParsedPcs& out, bool online = false)
		{
			if (requests.isEmpty())
				return "Add at least one PC";
			if (requests.size() > kMaxSeatPcs)
				return QString("A license holds at most %1 PCs (%2 given)").arg(kMaxSeatPcs).arg(requests.size());
			for (int i = 0; i < requests.size(); ++i)
			{
				const PcRequest& r = requests[i];
				ParsedPc p;
				p.name = r.name.trimmed();
				if (!validPcName(p.name))
					return QString("PC %1: the name needs 1 to 64 characters").arg(i + 1);
				const QString who = QString("PC '%1'").arg(p.name);
				for (const ParsedPc& q : out.list)
					if (q.name.compare(p.name, Qt::CaseInsensitive) == 0)
						return who + ": the name is used twice";
				const QString text = r.requestText.trimmed();
				if (text.isEmpty())
				{
					bool known = false;
					for (const SeatPc& e : existing)
						known = known || e.hardwareId == r.hardwareId;
					if (!known)
						return who + ": paste the request code of this PC";
					p.hardwareId = r.hardwareId;
					p.kept = true;
				}
				else
				{
					HardwareId::LicenseRequest req;
					HardwareId::RequestError err = HardwareId::RequestError::None;
					const bool ok = HardwareId::parseLicenseRequest(text.toStdString(), req, &err);
					p.hardwareId = QString::fromStdString(online ? req.onlineHardwareId : req.hardwareId);
					p.machineKey = online ? std::string() : req.machineKey;
					wipeStd(req.machineKey);
					if (!ok)
						return who + (err == HardwareId::RequestError::Checksum
							? ": the request code contains a typo (checksum does not match), copy it again"
							: ": this is not a request code or a hardware id");
					if (online ? (req.onlineComponents != 0 && req.onlineComponents != effectiveOnlineComponents(doc))
							   : (req.components != 0 && req.components != static_cast<std::uint32_t>(doc.hardwareComponents)))
						return who + ": the request was made with other hardware components (app built with an older license header?)";
				}
				for (const ParsedPc& q : out.list)
					if (q.hardwareId == p.hardwareId)
						return who + QString(" has the same hardware id as PC '%1'").arg(q.name);
				out.list.append(p);
			}
			return QString();
		}
	}

	quint32 effectiveOnlineComponents(const ProjectDocument& doc)
	{
		return static_cast<quint32>(doc.checks.onlineComponents != 0 ? doc.checks.onlineComponents : doc.hardwareComponents);
	}

	QString validatePcRequests(const ProjectDocument& doc, const QList<PcRequest>& pcs, const QList<SeatPc>& existing, bool online, QList<SeatPc>* resolved)
	{
		ParsedPcs parsed;
		const QString err = parsePcRequests(doc, pcs, existing, parsed, online);
		if (err.isEmpty() && resolved)
		{
			resolved->clear();
			for (const ParsedPc& p : parsed.list)
				resolved->append({ p.name, p.hardwareId });
		}
		return err;
	}

	QString profileRefusal(const ProjectDocument& doc, const QString& validFrom, const QString& validUntil,
						   bool bound, const QString& templateName)
	{
		const CheckProfile& c = doc.checks;
		if (c.time == "off")
		{
			if (!validFrom.isEmpty() || !validUntil.isEmpty())
				return "This project's check profile does not use dates (time checks are off).";
			const int ti = templateName.isEmpty() ? -1 : templateIndex(doc, templateName);
			if (ti >= 0 && doc.templates[ti].validDays > 0)
				return "This template has a validity period, but the check profile does not use dates (time checks are off).";
		}
		else if (c.time == "required" && validUntil.isEmpty())
			return "The check profile requires an end date.";
		if (c.binding == "off" && bound)
			return "The check profile does not use machine binding (binding is off).";
		if (c.binding == "required" && !bound)
			return "The check profile requires binding to a machine.";
		if (c.tpmKey == "required" && !bound)
			return "The check profile requires a TPM key, which only a bound license has.";
		if (bound && doc.hardwareComponents == 0)
			return "The project has no hardware components selected, so a license cannot be bound.";
		return QString();
	}

	IssueResult issueOfflineLicense(ProjectDocument& doc, const OfflineIssue& issue)
	{
		if (!doc.offlineMode)
			return issueFail("The offline mode is not enabled in this project");
		if (doc.offlineKey.privatePem.isEmpty())
			return issueFail("The project has no offline key");
		const QString validUntil = endOfDay(issue.validUntil);
		QString why;
		if (!validateValues(doc, issue.values, &why) || !validateValidity(issue.validFrom, validUntil, &why) ||
			!validateNotExpired(validUntil, &why))
			return issueFail(why);
		const bool listed = !issue.pcs.isEmpty();
		why = profileRefusal(doc, issue.validFrom, validUntil, issue.bind || listed, issue.templateName);
		if (!why.isEmpty())
			return issueFail(why);
		const bool hasRequestText = !issue.requestText.trimmed().isEmpty();
		if (listed && (issue.bind || hasRequestText))
			return issueFail("Bind the license to one PC or to a list of PCs, not both");
		if (issue.bind && !hasRequestText)
			return issueFail("To bind the license, paste a request code or a hardware id");
		if (!issue.bind && hasRequestText)
			return issueFail("A request code was given but the license is not set to be bound");

		QString licenseName = issue.name;
		if (!issue.customerId.isEmpty())
		{
			const Customer* c = nullptr;
			for (const Customer& x : doc.customers)
				if (x.id == issue.customerId)
					c = &x;
			if (!c)
				return issueFail("No such customer");
			if (licenseName.isEmpty())
				licenseName = !c->name.isEmpty() ? c->name : c->company;
		}

		std::string hardwareId, machineKey, tpmName, tpmDer;
		WipeOnExit wipeMachineKey{ machineKey };
		HardwareId::RequestError requestErr;
		std::uint32_t requestMask = 0;
		if (issue.bind && !HardwareId::parseLicenseRequest(issue.requestText.toStdString(), hardwareId, machineKey, tpmName, tpmDer, &requestErr, &requestMask))
			return issueFail(requestErr == HardwareId::RequestError::Checksum
				? "The request code contains a typo (checksum does not match). Ask the customer to copy it again."
				: "This is not a license request code or a hardware id");
		if (issue.bind && requestMask != 0 && requestMask != static_cast<std::uint32_t>(doc.hardwareComponents))
			return issueFail("This request was made with other hardware components (app built with an old license header?)");

		// TPM key (LM-29): only for a bound license and only when the profile uses it.
		const bool useTpm = issue.bind && doc.checks.tpmKey != "off" && !tpmDer.empty();
		QString note;
		if (issue.bind && doc.checks.tpmKey == "required" && tpmDer.empty())
			return issueFail("The customer's PC sent no TPM key (the app must be built with TPM binding, and the PC needs a TPM 2.0)");
		if (issue.bind && doc.checks.tpmKey == "preferred" && tpmDer.empty())
			note = "Issued without a TPM key: the request had none (the app must be built with TPM binding, and the PC needs a TPM 2.0).";

		// Seat list (LM-53): no TPM key in schema 4.
		ParsedPcs parsedPcs;
		if (listed)
		{
			if (doc.checks.tpmKey == "required")
				return issueFail("The check profile requires a TPM key, which a license for a list of PCs cannot have");
			why = parsePcRequests(doc, issue.pcs, QList<SeatPc>(), parsedPcs);
			if (!why.isEmpty())
				return issueFail(why);
			if (doc.checks.tpmKey == "preferred")
				note = "Issued without a TPM key: a license for a list of PCs has none.";
			QStringList bare;
			for (const ParsedPc& p : parsedPcs.list)
				if (p.machineKey.empty())
					bare << "'" + p.name + "'";
			if (!bare.isEmpty())
				note += QString(note.isEmpty() ? "" : " ") + "PC " + bare.join(", ") + " has a bare hardware id: the application key is not wrapped for it and deriveSecret does not work there.";
		}
		bool anyMachineKey = false;
		for (const ParsedPc& p : parsedPcs.list)
			anyMachineKey = anyMachineKey || !p.machineKey.empty();

		// Work on a copy of the app key state: the document changes only when everything worked.
		const bool hadAppKey = !doc.appKeyHex.isEmpty();
		if ((!machineKey.empty() || useTpm || anyMachineKey) && !ensureAppKey(doc))
			return issueFail("No application key could be created");

		auto undo = [&]() { if (!hadAppKey) wipeString(doc.appKeyHex); };

		License lic;
		std::string id = License::generateLicenseId();
		std::string nonceSource = License::generateAppKey();
		if (id.empty() || nonceSource.size() < 32)
		{
			undo();
			return issueFail("No random numbers available");
		}
		lic.setLicenseId(id);
		lic.setNonce(nonceSource.substr(0, 32));
		wipeStd(nonceSource);
		lic.setName(licenseName.toStdString());
		const QMap<QString, QString> issueValues = enabledValues(doc, issue.values);
		lic.setLicenseData(toStdMap(issueValues));
		lic.setHardwareId(hardwareId);
		lic.setValidFrom(issue.validFrom.toStdString());
		lic.setValidUntil(validUntil.toStdString());
		if (listed)
		{
			lic.setSchema(4);
			std::string app = doc.appKeyHex.toStdString();
			bool added = true;
			for (ParsedPc& p : parsedPcs.list)
				added = added && (p.machineKey.empty() ? lic.addSeat(p.hardwareId.toStdString())
														: lic.addSeat(p.hardwareId.toStdString(), app, p.machineKey));
			wipeStd(app);
			if (!added)
			{
				undo();
				return issueFail("The PC list could not be added to the license");
			}
		}
		if (!machineKey.empty() || useTpm)
		{
			std::string app = doc.appKeyHex.toStdString();
			// machine key first: wrapAppKeyTpm clears it again for the policy "required"
			bool wrapped = machineKey.empty() || lic.wrapAppKey(app, machineKey);
			if (wrapped && useTpm)
				wrapped = lic.wrapAppKeyTpm(app, tpmName, tpmDer, doc.checks.tpmKey == "required" ? License::TpmPolicy::required : License::TpmPolicy::preferred);
			wipeStd(app);
			wipeStd(machineKey);
			if (!wrapped)
			{
				undo();
				return issueFail("The application key could not be wrapped");
			}
		}
		if (!signWithProjectKey(doc, lic))
		{
			undo();
			return issueFail("The license could not be signed with the project's key");
		}

		LicenseRecord rec;
		rec.licenseId = QString::fromStdString(id);
		rec.hash = sha256Hex(rec.licenseId.toUtf8());
		if (licenseIndex(doc, rec.hash) >= 0)
		{
			undo();
			return issueFail("This license id exists already");
		}
		rec.kind = "offline";
		rec.customerId = issue.customerId;
		rec.templateName = issue.templateName;
		rec.values = issueValues;
		rec.seats = listed ? static_cast<int>(parsedPcs.list.size()) : 1;
		for (const ParsedPc& p : parsedPcs.list)
			rec.pcs.append({ p.name, p.hardwareId });
		rec.validFrom = issue.validFrom;
		rec.validUntil = validUntil;
		rec.hardwareId = QString::fromStdString(hardwareId);
		rec.wrappedKey = !lic.getWrappedKey().empty() || anyMachineKey;
		rec.file = QString::fromStdString(lic.saveToString());
		rec.createdAt = currentIsoUtc();
		appendHistory(rec, "created", issue.templateName);
		appendHistory(rec, "file issued", listed ? QString("bound to %1 PCs").arg(rec.pcs.size())
												 : rec.hardwareId.isEmpty() ? QString() : "bound to " + rec.hardwareId.left(12));
		doc.licenses.append(rec);

		IssueResult r;
		r.ok = true;
		r.hash = rec.hash;
		r.fileText = rec.file;
		r.note = note;
		return r;
	}

	bool hardwareSettingsLocked(const ProjectDocument& doc)
	{
		for (const LicenseRecord& l : doc.licenses)
			if (l.kind == "offline" && !l.legacy && (!l.hardwareId.isEmpty() || !l.pcs.isEmpty()))
				return true;
		return false;
	}

	bool onlineComponentsLocked(const ProjectDocument& doc)
	{
		for (const LicenseRecord& l : doc.licenses)
			if (l.kind == "online")
				return true;
		return false;
	}

	int countNotMeetingProfile(const ProjectDocument& doc, const CheckProfile& profile)
	{
		int n = 0;
		for (const LicenseRecord& l : doc.licenses)
		{
			if (l.kind != "offline" || l.legacy)
				continue;
			bool bad = (profile.time == "required" && l.validUntil.isEmpty()) || (profile.binding == "required" && !recordBound(l));
			if (!bad && profile.tpmKey == "required")
			{
				License lic;
				bad = !lic.loadFromString(l.file.toStdString()) || lic.getTpmPolicy() != License::TpmPolicy::required;
			}
			n += bad;
		}
		return n;
	}

	IssueResult reissueOfflineLicense(ProjectDocument& doc, QString hash, const ReissueChanges& changes)
	{
		int idx = licenseIndex(doc, hash);
		if (idx < 0)
			return issueFail("No such license");
		LicenseRecord& rec = doc.licenses[idx];
		if (rec.kind != "offline")
			return issueFail("Only offline licenses are re-issued");
		if (rec.legacy || rec.licenseId.isEmpty())
			return issueFail("A legacy license has no license id and cannot be re-issued");
		if (!doc.offlineMode)
			return issueFail("The offline mode is not enabled in this project");
		if (doc.offlineKey.privatePem.isEmpty())
			return issueFail("The project has no offline key");

		const bool listed = !rec.pcs.isEmpty();
		if (changes.setPcs && !listed)
			return issueFail("Only a license with a PC list can change its PCs");
		QMap<QString, QString> values = enabledValues(doc, changes.setValues ? changes.values : rec.values);
		QString from = changes.setValidity ? changes.validFrom : rec.validFrom;
		QString until = changes.setValidity ? endOfDay(changes.validUntil) : rec.validUntil;
		QString why;
		if (!validateValues(doc, values, &why) || !validateValidity(from, until, &why) || !validateNotExpired(until, &why))
			return issueFail(why);
		why = profileRefusal(doc, from, until, recordBound(rec));
		if (!why.isEmpty())
		{
			const bool bound = recordBound(rec);
			const bool bindingProblem = (doc.checks.binding == "off" && bound) || (doc.checks.binding == "required" && !bound) ||
									  (doc.checks.tpmKey == "required" && !bound);
			return issueFail(bindingProblem ? why + " This needs a new license with a request code." : why);
		}

		// The stored file carries name, binding and wrapped key; only values, validity,
		// issuedAt and nonce change.
		License lic;
		if (!lic.loadFromString(rec.file.toStdString()) || lic.getSchema() != (listed ? 4 : 3) ||
			lic.getLicenseId() != rec.licenseId.toStdString())
			return issueFail("The stored license file cannot be read");
		// The TPM fields stay as they are; a profile that now requires the TPM cannot be met by a license without it.
		if (doc.checks.tpmKey == "required" && lic.getTpmPolicy() != License::TpmPolicy::required)
			return issueFail("The check profile requires a TPM key and this license has none. This needs a new license with a request code.");
		const std::string wrappedBefore = lic.getWrappedKey();
		const std::vector<License::SeatEntry> seatsBefore = lic.getSeats();
		ParsedPcs parsedPcs;
		QStringList added, removed, renamed;
		QList<SeatPc> newPcs;
		if (changes.setPcs)
		{
			why = parsePcRequests(doc, changes.pcs, rec.pcs, parsedPcs);
			if (!why.isEmpty())
				return issueFail(why);
			bool anyNewKey = false;
			for (const ParsedPc& p : parsedPcs.list)
				anyNewKey = anyNewKey || (!p.kept && !p.machineKey.empty());
			if (anyNewKey && !ensureAppKey(doc))
				return issueFail("No application key could be created");
			QSet<QString> keep;
			for (const ParsedPc& p : parsedPcs.list)
				keep.insert(p.hardwareId);
			for (const SeatPc& e : rec.pcs)
				if (!keep.contains(e.hardwareId))
				{
					removed << e.name;
					lic.removeSeat(e.hardwareId.toStdString());
				}
			std::string app = doc.appKeyHex.toStdString();
			bool ok = true;
			for (ParsedPc& p : parsedPcs.list)
			{
				newPcs.append({ p.name, p.hardwareId });
				if (p.kept)
				{
					for (const SeatPc& e : rec.pcs)
						if (e.hardwareId == p.hardwareId && e.name != p.name)
							renamed << e.name + " -> " + p.name;
					continue;
				}
				added << p.name;
				ok = ok && (p.machineKey.empty() ? lic.addSeat(p.hardwareId.toStdString())
												 : lic.addSeat(p.hardwareId.toStdString(), app, p.machineKey));
			}
			wipeStd(app);
			if (!ok)
				return issueFail("The PC list could not be changed");
		}
		std::string nonceSource = License::generateAppKey();
		if (nonceSource.size() < 32)
			return issueFail("No random numbers available");
		lic.setNonce(nonceSource.substr(0, 32));
		wipeStd(nonceSource);
		lic.setIssuedAt(std::string());   // signLicense sets the current time
		lic.setLicenseData(toStdMap(values));
		lic.setValidFrom(from.toStdString());
		lic.setValidUntil(until.toStdString());
		if (!signWithProjectKey(doc, lic) || lic.getWrappedKey() != wrappedBefore || (!changes.setPcs && lic.getSeats() != seatsBefore))
			return issueFail("The license could not be signed with the project's key");

		QStringList keys = changedKeys(rec.values, values);
		if (!keys.isEmpty())
			appendHistory(rec, "properties changed", keys.join(", "));
		if (from != rec.validFrom || until != rec.validUntil)
			appendHistory(rec, "validity changed", QString("%1 - %2 -> %3 - %4").arg(rec.validFrom, rec.validUntil, from, until));
		rec.values = values;
		rec.validFrom = from;
		rec.validUntil = until;
		rec.file = QString::fromStdString(lic.saveToString());
		IssueResult r;
		if (changes.setPcs)
		{
			QStringList parts;
			if (!added.isEmpty())
				parts << "added " + added.join(", ");
			if (!removed.isEmpty())
				parts << "removed " + removed.join(", ");
			if (!renamed.isEmpty())
				parts << "renamed " + renamed.join(", ");
			if (!parts.isEmpty())
				appendHistory(rec, "PCs changed", parts.join("; "));
			rec.pcs = newPcs;
			rec.seats = static_cast<int>(newPcs.size());
			if (!removed.isEmpty())
				r.note = "Removed PCs keep working with the old license file until its end date: a file cannot be revoked offline.";
		}
		appendHistory(rec, "re-issued");

		r.ok = true;
		r.hash = rec.hash;
		r.fileText = rec.file;
		return r;
	}

	bool renamePc(ProjectDocument& doc, QString hash, QString hardwareId, QString name, QString* error)
	{
		int idx = licenseIndex(doc, hash);
		if (idx < 0)
			return fail(error, "No such license");
		name = name.trimmed();
		if (!validPcName(name))
			return fail(error, "The name needs 1 to 64 characters");
		LicenseRecord& rec = doc.licenses[idx];
		SeatPc* target = nullptr;
		for (SeatPc& p : rec.pcs)
		{
			if (p.hardwareId == hardwareId)
				target = &p;
			else if (p.name.compare(name, Qt::CaseInsensitive) == 0)
				return fail(error, "Another PC of this license has this name");
		}
		if (!target)
			return fail(error, "No such PC");
		if (target->name == name)
			return true;
		appendHistory(rec, "PC renamed", target->name + " -> " + name);
		target->name = name;
		return true;
	}

	bool assignLicense(ProjectDocument& doc, QString hash, QString customerId, QString* error)
	{
		int idx = licenseIndex(doc, hash);
		if (idx < 0)
			return fail(error, "No such license");
		QString who = "unassigned";
		if (!customerId.isEmpty())
		{
			const Customer* c = nullptr;
			for (const Customer& x : doc.customers)
				if (x.id == customerId)
					c = &x;
			if (!c)
				return fail(error, "No such customer");
			who = !c->name.isEmpty() ? c->name : c->company;
		}
		LicenseRecord& rec = doc.licenses[idx];
		if (rec.customerId == customerId)
			return true;
		rec.customerId = customerId;
		appendHistory(rec, "assigned", who);
		return true;
	}

	bool deleteLicenseRecord(ProjectDocument& doc, QString hash, QString* error)
	{
		int idx = licenseIndex(doc, hash);
		if (idx < 0)
			return fail(error, "No such license");
		if (doc.licenses[idx].onServer)
			return fail(error, "This license exists on the server and is deleted there (online view)");
		doc.licenses.removeAt(idx);
		return true;
	}

	// ---- State, delivery, file check ---------------------------------------------

	StateInfo licenseState(const LicenseRecord& record, const QString& nowIso, int machinesInUse)
	{
		StateInfo info;
		if (record.blocked)
		{
			info.state = LicenseState::blocked;
			return info;
		}
		qint64 now = 0, from = 0, until = 0;
		if (!parseTime(nowIso.isEmpty() ? currentIsoUtc() : nowIso, now))
			now = QDateTime::currentSecsSinceEpoch();
		const bool hasUntil = !record.validUntil.isEmpty() && parseTime(record.validUntil, until, true);
		const bool hasFrom = !record.validFrom.isEmpty() && parseTime(record.validFrom, from);
		if (hasUntil && until < now)
		{
			info.state = LicenseState::expired;
			return info;
		}
		if (hasFrom && from > now)
		{
			info.state = LicenseState::notYetValid;
			return info;
		}
		if (hasUntil && until - now <= 30LL * 86400)
		{
			info.state = LicenseState::expiring;
			info.daysLeft = static_cast<int>((until - now + 86399) / 86400);
			return info;
		}
		if (record.kind == "online" && machinesInUse >= 0 && machinesInUse >= record.seats)
		{
			info.state = LicenseState::seatsFull;
			return info;
		}
		return info;
	}

	QString stateText(const StateInfo& info)
	{
		switch (info.state)
		{
			case LicenseState::blocked:    return "Blocked";
			case LicenseState::expired:    return "Expired";
			case LicenseState::notYetValid: return "Not yet valid";
			case LicenseState::expiring:   return QString("Expiring in %1 days").arg(info.daysLeft);
			case LicenseState::seatsFull:  return "Seats full";
			case LicenseState::active:     return "Active";
		}
		return QString();
	}

	QString defaultDeliveryText()
	{
		return QString("Hello {customer},\n\nthank you for your purchase. Your product key: {licenseId}\nSeats: {seats}\nValid until: {validUntil}\n");
	}

	QString deliveryText(const ProjectDocument& doc, const LicenseRecord& record)
	{
		return expandDeliveryText(doc, record, doc.deliveryText.trimmed().isEmpty() ? defaultDeliveryText() : doc.deliveryText);
	}

	QString expandDeliveryText(const ProjectDocument& doc, const LicenseRecord& record, const QString& text)
	{
		QString customer, company;
		for (const Customer& c : doc.customers)
			if (c.id == record.customerId && !record.customerId.isEmpty())
			{
				customer = c.name;
				company = c.company;
			}
		const QString key = QString::fromStdString(License::formatProductKey(record.licenseId.toStdString()));
		const QString until = record.validUntil.isEmpty() ? QString("no end") : record.validUntil;

		static const QRegularExpression re("\\{(customer|company|licenseId|validUntil|seats)\\}");
		QString out;
		int pos = 0;
		auto it = re.globalMatch(text);
		while (it.hasNext())
		{
			QRegularExpressionMatch m = it.next();
			out += text.mid(pos, m.capturedStart() - pos);
			const QString name = m.captured(1);
			out += name == "customer" ? customer : name == "company" ? company : name == "licenseId" ? key
				   : name == "validUntil" ? until : QString::number(record.seats);
			pos = m.capturedEnd();
		}
		return out + text.mid(pos);
	}

	FileCheck checkLicenseFile(const ProjectDocument& doc, const QString& fileText, const QString& hardwareId, const QString& nowIso)
	{
		FileCheck r;
		const QByteArray bytes = fileText.toUtf8();
		if (bytes.size() > kMaxLicenseFile)
		{
			r.text = "The file is too large for a license";
			return r;
		}
		License lic;
		if (!lic.loadFromString(bytes.toStdString()) || (lic.getSchema() < 2 || lic.getSchema() > 4))
		{
			r.text = "This is not a license file";
			return r;
		}
		r.loaded = true;
		// A license file is signed by the offline key; a cached lease by the server key. Both belong to the project.
		std::string pub = offlinePublicKey(doc);
		if (pub.empty() || !lic.isVerified(pub))
		{
			std::string serverPub = doc.serverKey.publicPem.toStdString();
			if (serverPub.empty() && !doc.serverKey.privatePem.isEmpty())
			{
				std::string priv = doc.serverKey.privatePem.toStdString();
				serverPub = License::getPublicKeyFromPrivateKey(priv);
				wipeStd(priv);
			}
			if (!serverPub.empty() && lic.isVerified(serverPub))
			{
				pub = serverPub;
				r.keyName = "server key";
			}
		}
		else
			r.keyName = "offline key";
		r.boundTo = lic.getSchema() == 4 ? QString("%1 PCs").arg(lic.getSeats().size()) : QString::fromStdString(lic.getHardwareId()).left(12);
		const std::string hw = hardwareId.isEmpty() ? lic.getHardwareId() : hardwareId.toStdString();
		r.result = pub.empty() ? License::VerificationResult::invalidSignature
							   : lic.check(pub, hw, nowIso.toStdString());
		r.text = QString::fromStdString(License::toString(r.result));
		if (!lic.getLicenseId().empty())
		{
			// Only a license with a valid signature may name itself.
			if (!r.keyName.isEmpty())
			{
				r.licenseId = QString::fromStdString(License::formatProductKey(lic.getLicenseId()));
				const QString hash = sha256Hex(QByteArray::fromStdString(lic.getLicenseId()));
				if (licenseIndex(doc, hash) >= 0)
					r.matchedHash = hash;
			}
		}
		else
		{
			// Old generator file: its record is identified by the hash of the exact file text.
			const QString hash = sha256Hex(bytes);
			int idx = licenseIndex(doc, hash);
			if (idx >= 0 && doc.licenses[idx].legacy)
				r.matchedHash = hash;
		}
		return r;
	}
}
