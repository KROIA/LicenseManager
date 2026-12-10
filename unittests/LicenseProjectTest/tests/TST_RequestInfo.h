#pragma once

#include "UnitTest.h"
#include "LicenseManager.h"
#include "RequestInfo.h"
#include <QJsonDocument>
#include <QJsonObject>
#include <QCryptographicHash>

/* Feedback text logic of the request code field. */

class TST_RequestInfo : public UnitTest::Test
{
	TEST_CLASS(TST_RequestInfo)
public:
	TST_RequestInfo()
		: Test("TST_RequestInfo")
	{
		ADD_TEST(TST_RequestInfo::kinds);
	}

private:
	TEST_FUNCTION(kinds)
	{
		TEST_START;
		using LicenseTool::RequestInfo;
		TEST_ASSERT(LicenseTool::analyzeRequest("").kind == RequestInfo::notBound);
		RequestInfo ws = LicenseTool::analyzeRequest("  \n\t ");
		TEST_ASSERT(ws.kind == RequestInfo::whitespaceOnly && ws.canIssue(false) && !ws.canIssue(true));
		TEST_ASSERT(LicenseTool::analyzeRequest("").canIssue(false) && !LicenseTool::analyzeRequest("").canIssue(true));
		TEST_ASSERT(LicenseTool::analyzeRequest("hello").kind == RequestInfo::invalid);
		TEST_ASSERT(!LicenseTool::analyzeRequest("LMREQ1:xx").canIssue(true) && !LicenseTool::analyzeRequest("LMREQ1:xx").canIssue(false));
		const QString hw(64, 'a');
		RequestInfo bare = LicenseTool::analyzeRequest(" " + hw + "\n");
		TEST_ASSERT(bare.kind == RequestInfo::boundNoKey && bare.hardwareIdPrefix == hw.left(12));
		TEST_ASSERT(bare.canIssue(true) && !bare.canIssue(false));
		// Synthetic request code (fixed ids, no real hardware).
		const QString key = QString("fedcba9876543210").repeated(4);
		QJsonObject o;
		o["h"] = hw;
		o["k"] = key;
		const QString req = "LMREQ1:" + QString::fromLatin1(QJsonDocument(o).toJson(QJsonDocument::Compact)
																.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
		RequestInfo r = LicenseTool::analyzeRequest(req);
		TEST_ASSERT(r.kind == RequestInfo::boundWrapped && r.canIssue(true) && !r.canIssue(false));
		TEST_ASSERT(r.hardwareIdPrefix == hw.left(12));
		TEST_ASSERT(!r.text().contains(key) && !r.text().contains(req) && !r.hardwareIdPrefix.contains(key));
		// A code with a check suffix: a mistyped character is reported as a typo.
		const QString withSum = req + "." + QString::fromLatin1(QCryptographicHash::hash(("LMREQCHK1\x1e" + req).toUtf8(), QCryptographicHash::Sha256).toHex().left(8));
		TEST_ASSERT(LicenseTool::analyzeRequest(withSum).kind == RequestInfo::boundWrapped);
		QString typo = withSum;
		typo[10] = typo[10] == 'A' ? 'B' : 'A';
		RequestInfo ty = LicenseTool::analyzeRequest(typo);
		TEST_ASSERT(ty.kind == RequestInfo::typo && ty.text().contains("typo") && !ty.canIssue(true));
		// The machine key parsed from a request made on this machine never appears either.
		const std::string real = LicenseManager::HardwareId::makeLicenseRequest();
		if (!real.empty())
		{
			std::string h2, k2;
			TEST_ASSERT(LicenseManager::HardwareId::parseLicenseRequest(real, h2, k2) && !k2.empty());
			RequestInfo r2 = LicenseTool::analyzeRequest(QString::fromStdString(real));
			TEST_ASSERT(r2.kind == RequestInfo::boundWrapped && !r2.text().contains(QString::fromStdString(k2)));
		}
	}
};

TEST_INSTANTIATE(TST_RequestInfo);
