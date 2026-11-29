#include "image_contract.hpp"
#include "image_file.hpp"
#include <set>

namespace nf::image
{
namespace
{
[[noreturn]] void invalid() { throw Error("image_contract_invalid"); }
const Json::Object &object(const Json &value)
{
    const auto *result = std::get_if<Json::Object>(&value.value);
    if (!result)
        invalid();
    return *result;
}
const Json::Array &array(const Json &value)
{
    const auto *result = std::get_if<Json::Array>(&value.value);
    if (!result)
        invalid();
    return *result;
}
const std::string &string(const Json &value)
{
    const auto *result = std::get_if<std::string>(&value.value);
    if (!result)
        invalid();
    return *result;
}
void fields(const Json &value, std::initializer_list<std::string_view> expected)
{
    const auto &obj = object(value);
    if (obj.size() != expected.size())
        invalid();
    for (auto key : expected)
        if (!obj.contains(key))
            invalid();
}
bool hex_digest(std::string_view text)
{
    if (text.size() != 64)
        return false;
    for (auto c : text)
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')))
            return false;
    return true;
}
uint32_t decimal(const Json &value, bool nonzero = false)
{
    const auto &text = string(value);
    if (text.empty() || text.size() > 10 || (text.size() > 1 && text.front() == '0'))
        invalid();
    uint64_t result = 0;
    for (auto c : text)
    {
        if (c < '0' || c > '9')
            invalid();
        result = result * 10 + c - '0';
        if (result > UINT32_MAX)
            invalid();
    }
    if (nonzero && !result)
        invalid();
    return static_cast<uint32_t>(result);
}
bool identifier(std::string_view text)
{
    if (text.empty() || text.size() > 96 || text.front() < 'a' || text.front() > 'z')
        return false;
    for (auto c : text)
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-'))
            return false;
    return true;
}
bool export_name(std::string_view text)
{
    if (text.empty() || text.size() > 512)
        return false;
    for (auto c : text)
        if (c < 0x20 || c > 0x7e)
            return false;
    return true;
}
std::string sha(std::string_view bytes)
{
    return digest(std::span(reinterpret_cast<const uint8_t *>(bytes.data()), bytes.size()));
}
struct Outcome
{
    bool matched = false;
    std::string reason = "not_evaluated";
};
std::string compare(const SymbolRequirement &required, const Image &model,
                    std::span<const uint8_t> bytes)
{
    uint32_t rva = required.selector;
    if (required.lookup != LookupKind::rva)
    {
        const auto *symbol = required.lookup == LookupKind::name ? model.named(required.name)
                                                                 : model.ordinal(required.selector);
        if (!symbol)
            return "symbol_absent";
        if (!symbol->forwarder.empty())
            return "forwarded_export";
        rva = symbol->rva;
    }
    if (rva != required.expected_rva)
        return "rva_mismatch";
    Region span;
    try
    {
        span = model.locate(rva, required.length);
    }
    catch (const Error &)
    {
        return "span_invalid";
    }
    if (!span.file_offset)
        return "span_not_file_backed";
    bool matches = false;
    switch (required.region)
    {
    case RequiredRegion::code:
        matches = span.kind == RegionKind::code && !span.writable;
        break;
    case RequiredRegion::read_only_data:
        matches =
            span.kind == RegionKind::data && span.readable && !span.executable && !span.writable;
        break;
    case RequiredRegion::writable_data:
        matches =
            span.kind == RegionKind::data && span.readable && !span.executable && span.writable;
        break;
    }
    if (!matches)
        return "region_mismatch";
    const auto offset = *span.file_offset;
    if (uint64_t{offset} + required.length > bytes.size())
        return "span_invalid";
    return digest(bytes.subspan(offset, required.length)) == required.sha256 ? "match"
                                                                             : "span_hash_mismatch";
}
} // namespace

Contract parse_contract(std::string_view text)
{
    if (text.size() > max_contract_size)
        throw Error("image_contract_limit");
    Json input;
    try
    {
        input = parse_json_exact_limited(text, max_contract_size, 4096);
    }
    catch (const ParseError &)
    {
        invalid();
    }
    fields(input, {"format", "scope", "image_sha256", "image_kind", "symbols",
                   "activation_authorized", "engine_adapter_ready", "game_tested"});
    if (input.at("format").number_token() != "1" ||
        string(input.at("scope")) != "offline-symbol-contract")
        invalid();
    for (auto key : {"activation_authorized", "engine_adapter_ready", "game_tested"})
    {
        const auto *value = std::get_if<bool>(&input.at(key).value);
        if (!value || *value)
            throw Error("image_contract_readiness_refused");
    }
    Contract result;
    result.image_sha256_ = string(input.at("image_sha256"));
    if (!hex_digest(result.image_sha256_))
        invalid();
    const auto &kind = string(input.at("image_kind"));
    if (kind != "exe" && kind != "dll")
        invalid();
    result.dll_ = kind == "dll";
    const auto &symbols = array(input.at("symbols"));
    if (symbols.empty() || symbols.size() > 256)
        invalid();
    std::set<std::string> ids, lookups;
    for (const auto &item : symbols)
    {
        fields(item, {"id", "lookup", "expected_rva", "length", "sha256", "region"});
        SymbolRequirement required;
        required.id = string(item.at("id"));
        required.sha256 = string(item.at("sha256"));
        if (!identifier(required.id) || !hex_digest(required.sha256) ||
            !ids.insert(required.id).second)
            invalid();
        required.expected_rva = decimal(item.at("expected_rva"), true);
        required.length = decimal(item.at("length"), true);
        if (required.length > 65536)
            invalid();
        const auto &region = string(item.at("region"));
        if (region == "code")
            required.region = RequiredRegion::code;
        else if (region == "read_only_data")
            required.region = RequiredRegion::read_only_data;
        else if (region == "writable_data")
            required.region = RequiredRegion::writable_data;
        else
            invalid();
        const auto &lookup = object(item.at("lookup"));
        if (lookup.size() != 1)
            invalid();
        const auto &[key, value] = *lookup.begin();
        std::string identity = key + ":";
        if (key == "name")
        {
            required.lookup = LookupKind::name;
            required.name = string(value);
            if (!export_name(required.name))
                invalid();
            identity += required.name;
        }
        else if (key == "ordinal" || key == "rva")
        {
            required.lookup = key == "ordinal" ? LookupKind::ordinal : LookupKind::rva;
            required.selector = decimal(value, key == "rva");
            if (key == "rva" && required.selector != required.expected_rva)
                invalid();
            identity += std::to_string(required.selector);
        }
        else
            invalid();
        if (!lookups.insert(identity).second)
            invalid();
        result.symbols_.push_back(std::move(required));
    }
    result.fingerprint_ = sha(to_json(input));
    return result;
}

Json verify_contract(const Contract &contract, std::span<const uint8_t> bytes)
{
    if (contract.symbols_.empty() || contract.symbols_.size() > 256 ||
        !hex_digest(contract.fingerprint_) || !hex_digest(contract.image_sha256_))
        invalid();
    const auto image_hash = digest(bytes);
    const bool identity = image_hash == contract.image_sha256_;
    std::vector<Outcome> outcomes(contract.symbols_.size());
    std::string reason = "image_hash_mismatch";
    if (identity)
    {
        const auto model = parse(bytes);
        if (model.is_dll() != contract.dll_)
            reason = "image_kind_mismatch";
        else
        {
            reason = "requirements_mismatch";
            for (size_t i = 0; i < outcomes.size(); ++i)
            {
                outcomes[i].reason = compare(contract.symbols_[i], model, bytes);
                outcomes[i].matched = outcomes[i].reason == "match";
            }
        }
    }
    size_t matched = 0;
    Json::Array requirements;
    for (size_t i = 0; i < outcomes.size(); ++i)
    {
        matched += outcomes[i].matched;
        requirements.emplace_back(Json::Object{{"index", Json(std::to_string(i + 1))},
                                               {"matched", Json(outcomes[i].matched)},
                                               {"reason", Json(outcomes[i].reason)}});
    }
    const bool all = identity && matched == outcomes.size();
    if (all)
        reason = "match";
    Json::Array unverified;
    for (auto value : {"core_abi", "engine_lifecycle", "engine_thread", "rtti", "call_signatures",
                       "semantic_behavior"})
        unverified.emplace_back(std::string(value));
    return Json(Json::Object{
        {"format", Json(std::string("1"))},
        {"scope", Json(std::string("offline-symbol-contract"))},
        {"status", Json(std::string(all ? "static_contract_match" : "static_contract_mismatch"))},
        {"reason", Json(reason)},
        {"image_identity_match", Json(identity)},
        {"image_sha256", Json(image_hash)},
        {"contract_sha256", Json(contract.fingerprint_)},
        {"requirement_count", Json(std::to_string(outcomes.size()))},
        {"matched", Json(std::to_string(matched))},
        {"requirements", Json(std::move(requirements))},
        {"activation_authorized", Json(false)},
        {"engine_adapter_ready", Json(false)},
        {"game_tested", Json(false)},
        {"unverified_requirements", Json(std::move(unverified))}});
}
} // namespace nf::image
