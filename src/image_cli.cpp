#include "image_contract.hpp"
#include "image_file.hpp"
#include "json.hpp"
#include <algorithm>
#include <iostream>
#include <limits>
#include <neonforge/image.hpp>
#include <neonforge/linkage.hpp>
#include <neonforge/unwind.hpp>

namespace
{
using nf::Json;
using namespace nf::image;
uint32_t number(std::wstring_view text)
{
    if (text.empty() || text.size() > 10 || (text.size() > 1 && text.front() == L'0'))
        throw Error("image_arguments");
    uint64_t result = 0;
    for (auto c : text)
    {
        if (c < L'0' || c > L'9')
            throw Error("image_arguments");
        result = result * 10 + c - L'0';
        if (result > UINT32_MAX)
            throw Error("image_arguments");
    }
    return static_cast<uint32_t>(result);
}
std::string ascii(std::wstring_view text)
{
    if (text.empty() || text.size() > 512)
        throw Error("image_arguments");
    std::string result;
    for (auto c : text)
    {
        if (c < 0x20 || c > 0x7e)
            throw Error("image_arguments");
        result += static_cast<char>(c);
    }
    return result;
}
Json num(uint64_t n) { return Json(std::to_string(n)); }
Json::Object flags()
{
    return {{"format", num(1)},
            {"activation_authorized", Json(false)},
            {"engine_adapter_ready", Json(false)},
            {"game_tested", Json(false)}};
}
Json region(const Region &r)
{
    const char *kind = "mixed";
    switch (r.kind)
    {
    case RegionKind::headers:
        kind = "headers";
        break;
    case RegionKind::code:
        kind = "code";
        break;
    case RegionKind::data:
        kind = "data";
        break;
    case RegionKind::zero_fill:
        kind = "zero_fill";
        break;
    case RegionKind::mixed:
        break;
    }
    return Json(Json::Object{{"rva", num(r.rva)},
                             {"bytes", num(r.size)},
                             {"file_offset", r.file_offset ? num(*r.file_offset) : Json()},
                             {"kind", Json(std::string(kind))},
                             {"readable", Json(r.readable)},
                             {"writable", Json(r.writable)},
                             {"executable", Json(r.executable)}});
}
int unwind_command(int argc, wchar_t **argv)
{
    if (argc != 3 && argc != 5)
        throw Error("image_arguments");
    std::optional<uint32_t> query;
    if (argc == 5)
    {
        if (std::wstring_view(argv[3]) != L"--rva")
            throw Error("image_arguments");
        query = number(argv[4]);
    }
    const auto bytes = read_file(argv[2]);
    const auto table = parse_unwind(bytes);
    auto report = flags();
    report["status"] =
        Json(std::string(table.functions().empty() ? "unwind_absent" : "static_unwind_metadata"));
    report["file_sha256"] = Json(digest(bytes));
    report["function_count"] = num(table.functions().size());
    report["unwind_info_count"] = num(table.unwind_info_count());
    report["metadata_bytes"] = num(table.metadata_bytes());
    uint32_t chained = 0, handlers = 0, max_depth = 0;
    for (const auto &f : table.functions())
    {
        chained += bool(f.flags & 4);
        handlers += bool(f.handler_rva);
        max_depth = (std::max)(max_depth, uint32_t{f.chain_depth});
    }
    report["chained_functions"] = num(chained);
    report["handler_functions"] = num(handlers);
    report["max_chain_depth"] = num(max_depth);
    int result = 0;
    if (query)
    {
        const auto *f = table.function_at(*query);
        report["found"] = Json(f != nullptr);
        if (!f)
            result = 2;
        else
            report["function"] =
                Json(Json::Object{{"begin_rva", num(f->begin_rva)},
                                  {"end_rva", num(f->end_rva)},
                                  {"unwind_rva", num(f->unwind_rva)},
                                  {"primary_begin_rva", num(f->primary_begin_rva)},
                                  {"primary_end_rva", num(f->primary_end_rva)},
                                  {"chain_depth", num(f->chain_depth)},
                                  {"version", num(f->version)},
                                  {"prolog_bytes", num(f->prolog_size)},
                                  {"code_slots", num(f->code_slots)},
                                  {"operation_count", num(f->operation_count)},
                                  {"frame_register", num(f->frame_register)},
                                  {"frame_offset_bytes", num(f->frame_offset_bytes)},
                                  {"exception_handler", Json(bool(f->primary_flags & 1))},
                                  {"termination_handler", Json(bool(f->primary_flags & 2))}});
    }
    std::cout << nf::to_json(Json(std::move(report))) << '\n';
    return result;
}
int linkage_command(int argc, wchar_t **argv)
{
    if (argc != 3 && argc != 5)
        throw Error("image_arguments");
    std::optional<uint32_t> query;
    if (argc == 5)
    {
        if (std::wstring_view(argv[3]) != L"--rva")
            throw Error("image_arguments");
        query = number(argv[4]);
    }
    const auto bytes = read_file(argv[2]);
    const auto table = parse_linkage(bytes);
    auto report = flags();
    const bool present = table.has_import_directory() || table.has_relocation_directory() ||
                         table.has_iat_directory();
    report["status"] = Json(std::string(present ? "static_linkage_metadata" : "linkage_absent"));
    report["file_sha256"] = Json(digest(bytes));
    report["module_count"] = num(table.modules().size());
    report["import_count"] = num(table.imports().size());
    report["relocation_count"] = num(table.relocations().size());
    report["relocation_blocks"] = num(table.relocation_blocks());
    report["absolute_padding"] = num(table.absolute_padding());
    report["metadata_bytes"] = num(table.metadata_bytes());
    report["iat_directory_present"] = Json(table.has_iat_directory());
    report["imports_resolved"] = Json(false);
    report["relocations_applied"] = Json(false);
    uint32_t ordinal = 0;
    for (const auto &slot : table.imports())
        ordinal += slot.by_ordinal;
    report["ordinal_imports"] = num(ordinal);
    report["named_imports"] = num(table.imports().size() - ordinal);
    int result = 0;
    if (query)
    {
        const auto *slot = table.import_at(*query);
        const auto *reloc = table.relocation_at(*query);
        report["found"] = Json(slot || reloc);
        if (!slot && !reloc)
            result = 2;
        if (slot)
            report["import"] =
                Json(Json::Object{{"slot_rva", num(slot->rva)},
                                  {"lookup_rva", num(slot->lookup_rva)},
                                  {"module_index", num(slot->module_index + 1)},
                                  {"by_ordinal", Json(slot->by_ordinal)},
                                  {"ordinal", slot->by_ordinal ? num(slot->ordinal) : Json()},
                                  {"hint", slot->by_ordinal ? Json() : num(slot->hint)}});
        if (reloc)
            report["relocation"] = Json(Json::Object{{"target_rva", num(reloc->rva)},
                                                     {"type", num(reloc->type)},
                                                     {"bytes", num(reloc->width)}});
    }
    std::cout << nf::to_json(Json(std::move(report))) << '\n';
    return result;
}
int run(int argc, wchar_t **argv)
{
    if (argc < 3)
        throw Error("image_arguments");
    auto command = std::wstring_view(argv[1]);
    if (command == L"linkage")
        return linkage_command(argc, argv);
    if (command == L"unwind")
        return unwind_command(argc, argv);
    if (command == L"verify")
    {
        if (argc != 4)
            throw Error("image_arguments");
        const auto descriptor = read_file(argv[3], max_contract_size);
        const auto contract = parse_contract(
            std::string_view(reinterpret_cast<const char *>(descriptor.data()), descriptor.size()));
        const auto bytes = read_file(argv[2]);
        const auto report = verify_contract(contract, bytes);
        std::cout << nf::to_json(report) << '\n';
        return report.at("status").string() == "static_contract_match" ? 0 : 2;
    }
    bool span = command == L"span", code = false;
    bool query = false, by_name = false;
    std::string name;
    uint32_t ordinal = 0, rva = 0, length = 0;
    if (span)
    {
        if (argc != 5 && argc != 6)
            throw Error("image_arguments");
        rva = number(argv[3]);
        length = number(argv[4]);
        if (!length)
            throw Error("image_arguments");
        code = argc == 6;
        if (code && std::wstring_view(argv[5]) != L"--code")
            throw Error("image_arguments");
    }
    else if (command == L"inspect")
    {
        if (argc != 3 && argc != 5)
            throw Error("image_arguments");
        query = argc == 5;
        if (query)
        {
            by_name = std::wstring_view(argv[3]) == L"--symbol";
            if (by_name)
                name = ascii(argv[4]);
            else if (std::wstring_view(argv[3]) == L"--ordinal")
                ordinal = number(argv[4]);
            else
                throw Error("image_arguments");
        }
    }
    else
        throw Error("image_arguments");
    auto bytes = read_file(argv[2]);
    auto model = parse(bytes);
    auto report = flags();
    report["status"] = Json(std::string("static_metadata_only"));
    report["file_sha256"] = Json(digest(bytes));
    report["file_bytes"] = num(bytes.size());
    report["image_bytes"] = num(model.image_size());
    report["header_bytes"] = num(model.header_size());
    report["is_dll"] = Json(model.is_dll());
    int result = 0;
    if (span)
        report["span"] = region(code ? model.code_span(rva, length) : model.locate(rva, length));
    else
    {
        report["section_count"] = num(model.sections().size());
        report["export_slots"] = num(model.exports().size());
        report["named_exports"] = num(model.named_count());
        Json::Array sections;
        for (const auto &s : model.sections())
            sections.emplace_back(
                Json::Object{{"rva", num(s.rva)},
                             {"virtual_bytes", num(s.virtual_size)},
                             {"file_bytes", num(s.raw_size)},
                             {"file_offset", num(s.raw_offset)},
                             {"readable", Json(bool(s.characteristics & 0x40000000))},
                             {"writable", Json(bool(s.characteristics & 0x80000000))},
                             {"executable", Json(bool(s.characteristics & 0x20000000))}});
        report["sections"] = Json(std::move(sections));
        if (query)
        {
            const auto *symbol = by_name ? model.named(name) : model.ordinal(ordinal);
            report["found"] = Json(symbol != nullptr);
            if (!symbol)
                result = 2;
            else
            {
                const bool forwarded = !symbol->forwarder.empty();
                report["ordinal"] = num(symbol->ordinal);
                report["rva"] = num(symbol->rva);
                report["forwarded"] = Json(forwarded);
                if (!forwarded)
                    report["span"] = region(model.locate(symbol->rva, 1));
            }
        }
    }
    std::cout << nf::to_json(Json(std::move(report))) << '\n';
    return result;
}
} // namespace
int wmain(int argc, wchar_t **argv)
{
    try
    {
        return run(argc, argv);
    }
    catch (const nf::image::Error &error)
    {
        auto report = flags();
        report["error"] = Json(std::string(error.what()));
        std::cout << nf::to_json(Json(std::move(report))) << '\n';
    }
    catch (...)
    {
        auto report = flags();
        report["error"] = Json(std::string("image_internal_failure"));
        std::cout << nf::to_json(Json(std::move(report))) << '\n';
    }
    return 1;
}
