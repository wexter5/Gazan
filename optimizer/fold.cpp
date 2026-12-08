#include "compiler/gazan.hpp"

#include <bit>
#include <limits>

namespace gazan {
void foldConstants(std::vector<Instruction>& code) {
    std::vector<Instruction> result;
    result.reserve(code.size());
    for (const auto& instruction : code) {
        const auto count = result.size();
        if (instruction.op == Op::add && count >= 2
            && result[count - 2].op == Op::integer && result.back().op == Op::integer) {
            const auto left = std::bit_cast<std::int32_t>(result[count - 2].operand);
            const auto right = std::bit_cast<std::int32_t>(result.back().operand);
            const auto sum = static_cast<std::int64_t>(left) + right;
            if (sum >= std::numeric_limits<std::int32_t>::min()
                && sum <= std::numeric_limits<std::int32_t>::max()) {
                result.pop_back();
                result.back() = {
                    Op::integer, std::bit_cast<std::uint32_t>(static_cast<std::int32_t>(sum)), instruction.line
                };
                continue;
            }
        }
        result.push_back(instruction);
    }
    code = std::move(result);
}
}
