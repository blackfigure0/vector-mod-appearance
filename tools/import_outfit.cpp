#include <appearance/outfit.hpp>

#include <charconv>
#include <iostream>
#include <string_view>
#include <vector>

int main(int argc, char* argv[]) {
    if (argc < 3) {
        std::cerr << "Usage: appearance-import SCHEMA BODY [CLOTHING ...]\n";
        return 1;
    }
    const std::string_view schema_text(argv[1]);
    unsigned schema = 0;
    const auto end = schema_text.data() + schema_text.size();
    const auto parsed = std::from_chars(schema_text.data(), end, schema);
    if (parsed.ec != std::errc{} || parsed.ptr != end) {
        return 1;
    }
    std::vector<std::string_view> clothes(argv + 3, argv + argc);
    const auto outfit = appearance::import_outfit(schema, argv[2], clothes);
    if (!outfit) {
        std::cerr << "Invalid legacy appearance preset\n";
        return 1;
    }
    std::cout << static_cast<unsigned>(outfit->code()) << '\n';
}