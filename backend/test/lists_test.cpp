// Host test of the listupdate module's reading of the repository
// (modules/listupdate/lists.cpp).
#include "../modules/listupdate/lists.h"

#include <iostream>
#include <memory>

static int failures = 0;
#define CHECK(c) \
	do { \
		if (!(c)) { \
			std::cerr << __FILE__ << ":" << __LINE__ << ": " #c "\n"; \
			failures++; \
		} \
	} while (0)

int main()
{
	using namespace evo::lists;
	int p = 0;
	CHECK(positionOf("19.2E", p) && p == 192);
	CHECK(positionOf("9.0E", p) && p == 90);
	CHECK(positionOf("30.0W", p) && p == -300);
	CHECK(!positionOf("Vodafone", p) && !positionOf("19.2", p) && !positionOf("19.2East", p) && !positionOf("", p));
	CHECK(validId("19.2E") && !validId("..") && !validId("a/b") && !validId("") && !validId("a b"));

	const std::string js = R"({"tree":[
		{"path":"19.2E","type":"tree","sha":"d"},
		{"path":"19.2E/services.xml","sha":"0123456789abcdef"},
		{"path":"19.2E/bouquets.xml","sha":"fedcba9876543210"},
		{"path":"9.0E/services.xml","sha":"a"},{"path":"9.0E/bouquets.xml","sha":"b"},
		{"path":"Kabel/services.xml","sha":"a"},{"path":"Kabel/bouquets.xml","sha":"b"},
		{"path":"5.0W/services.xml","sha":"only"},
		{"path":"start/services.xml","sha":"a"},{"path":"start/bouquets.xml","sha":"b"},
		{"path":"README.md","sha":"a"},{"path":7}]})";
	Json::Value j;
	std::unique_ptr<Json::CharReader> rd(Json::CharReaderBuilder().newCharReader());
	CHECK(rd->parse(js.data(), js.data() + js.size(), &j, nullptr));
	auto r = regions(j);
	CHECK(r.size() == 3);
	if (r.size() == 3) {
		CHECK(r[0].id == "9.0E" && r[1].id == "19.2E" && r[1].position == 192 && r[1].version == "0123456789ab-fedcba987654");
		CHECK(r[2].id == "Kabel" && !r[2].sat);
	}
	CHECK(regions(Json::Value()).empty() && regions(Json::Value("x")).empty());

	CHECK(createdDate("<zapit api=\"4\">\n<!-- Datei erstellt am Dienstag, den 01.12.2026 12:00:00 [GMT] -->") == "2026-12-01");
	CHECK(createdDate("<zapit>") == "");
	const std::string d = document({"<sat/>", "<sat/>"});
	CHECK(d.find("<zapit") < d.find("<sat/>") && d.find("</zapit>") > d.rfind("<sat/>"));

	std::cerr << (failures ? std::to_string(failures) + " check(s) failed\n" : "lists: all checks passed\n");
	return failures ? 1 : 0;
}
