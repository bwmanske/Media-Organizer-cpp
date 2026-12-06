#include "harness.h"
#include "core/TvdbClient.h"

using namespace mo;

// Payload captured from https://api4.thetvdb.com/v4/search?query=Futurama&type=series
// (truncated to the fields the client reads). Note the ids: they are STRINGS.
static const char* kV4SearchPayload = R"({
  "status": "success",
  "data": [
    {
      "objectID": "series-73871",
      "id": "series-73871",
      "name": "Futurama",
      "year": "1999",
      "slug": "futurama",
      "type": "series",
      "tvdb_id": "73871"
    },
    {
      "objectID": "series-283351",
      "id": "series-283351",
      "name": "FutureMag",
      "year": "2014",
      "type": "series",
      "tvdb_id": "283351"
    }
  ]
})";

static void t_search_payload() {
    BEGIN_TEST("tvdb: v4 search payload parsing");
    // Regression: v4 serialises tvdb_id as a string, which used to leave the
    // series id at 0 and silently disable every episode lookup.
    const auto res = parseTvdbSearchResults(kV4SearchPayload);
    CHECK(res.size() == 2);
    if (res.size() == 2) {
        CHECK(res[0].id == 73871);
        CHECK_W(res[0].name, L"Futurama");
        CHECK_W(res[0].yearStr, L"1999");
        CHECK(res[1].id == 283351);
        CHECK_W(res[1].name, L"FutureMag");
    }

    // Older/numeric payloads still parse.
    const auto num = parseTvdbSearchResults(
        R"({"data":[{"tvdb_id":12345,"name":"Some Show","year":2001}]})");
    CHECK(num.size() == 1);
    if (num.size() == 1) {
        CHECK(num[0].id == 12345);
        CHECK_W(num[0].yearStr, L"2001");
    }

    // "id" is the fallback when tvdb_id is missing (the /search/series shape).
    const auto alt = parseTvdbSearchResults(R"({"data":[{"id":"series-987","name":"Alt"}]})");
    CHECK(alt.size() == 1 && alt[0].id == 987);

    // Non-numeric ids must not produce a bogus series id of 0 that the caller
    // would then use for /series/0/... requests.
    const auto bad = parseTvdbSearchResults(R"({"data":[{"id":"series-abc","name":"X"}]})");
    CHECK(bad.size() == 1 && bad[0].id == 0);

    CHECK(parseTvdbSearchResults("not json").empty());
    CHECK(parseTvdbSearchResults(R"({"data":[]})").empty());
    CHECK(parseTvdbSearchResults(R"({"data":{"name":"object, not array"}})").empty());
}

static void t_missing_fields() {
    BEGIN_TEST("tvdb: payload with missing optional fields");
    const auto res = parseTvdbSearchResults(R"({"data":[{"tvdb_id":"73871"}]})");
    CHECK(res.size() == 1);
    if (res.size() == 1) {
        CHECK(res[0].id == 73871);
        CHECK(res[0].name.empty());
        CHECK(res[0].yearStr.empty());
    }
    // Non-object entries in data are skipped, not turned into empty hits.
    const auto mixed = parseTvdbSearchResults(R"({"data":["junk",null,{"tvdb_id":"5"}]})");
    CHECK(mixed.size() == 1 && mixed[0].id == 5);
}

void tests_tvdb() {
    t_search_payload();
    t_missing_fields();
}
