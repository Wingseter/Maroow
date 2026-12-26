#include "agent_dispatch_internal.hpp"

#include <cstddef>
#include <iterator>
#include <string_view>

namespace marrow::editor {

namespace {

constexpr AgentOperationDoc kOperationDocs[] = {
#include "agent_operation_schemas.inc"
};

} // namespace

const AgentOperationDoc* find_agent_operation_doc(std::string_view name) noexcept {
    for (const AgentOperationDoc& doc : kOperationDocs) {
        if (doc.name == name) {
            return &doc;
        }
    }
    return nullptr;
}

namespace agent_detail {

const AgentOperationDoc* operation_docs() noexcept {
    return kOperationDocs;
}

std::size_t operation_doc_count() noexcept {
    return std::size(kOperationDocs);
}

} // namespace agent_detail

} // namespace marrow::editor
