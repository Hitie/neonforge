#include "image_contract.hpp"
#include "test.hpp"

using namespace nf::image;
static std::string contract_text()
{
    return R"({"format":1,"scope":"offline-symbol-contract","image_sha256":"0000000000000000000000000000000000000000000000000000000000000000","image_kind":"exe","symbols":[{"id":"original.entry","lookup":{"rva":"4096"},"expected_rva":"4096","length":"16","sha256":"0000000000000000000000000000000000000000000000000000000000000000","region":"code"}],"activation_authorized":false,"engine_adapter_ready":false,"game_tested":false})";
}
TEST(contract_moved_from_storage_cannot_be_a_vacuous_match)
{
    auto original = parse_contract(contract_text());
    auto owned = std::move(original);
    CHECK(owned.fingerprint().size() == 64);
    rejects<Error>([&] { (void)verify_contract(original, {}); });
}
TEST(contract_copies_own_their_validated_descriptor)
{
    auto original = parse_contract(contract_text());
    auto copy = original;
    auto changed = std::move(original);
    CHECK(copy.fingerprint() == changed.fingerprint());
    auto result = verify_contract(copy, {});
    CHECK(result.at("status").string() == "static_contract_mismatch");
    CHECK(!result.at("image_identity_match").boolean());
    CHECK(result.at("matched").string() == "0");
    CHECK(!result.at("activation_authorized").boolean());
}
TEST(contract_invalid_json_has_fixed_errors_and_bounded_input)
{
    for (auto bytes : {std::string(65537, ' '), std::string("["), std::string("\xc0\x80"),
                       std::string(65, '[') + "0" + std::string(65, ']')})
    {
        try
        {
            (void)parse_contract(bytes);
            CHECK(false);
        }
        catch (const Error &error)
        {
            CHECK(std::string_view(error.what()) == "image_contract_invalid" ||
                  std::string_view(error.what()) == "image_contract_limit");
        }
    }
}
int main() { return run_tests(); }
