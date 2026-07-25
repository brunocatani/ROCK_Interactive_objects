#include "mechanism/PersistedStateStore.h"

#include <cmath>

namespace rock_interactive_objects::mechanism
{
    namespace
    {
        [[nodiscard]] bool validState(
            const PersistedMechanismState& state) noexcept
        {
            return state.referenceFormId != 0 &&
                   state.definitionKey != 0 &&
                   std::isfinite(state.q) &&
                   state.q >= 0.0 &&
                   state.q <= 1.0;
        }
    }

    PersistedStateStoreResult PersistedStateStore::upsert(
        const PersistedMechanismState& state) noexcept
    {
        if (!validState(state)) {
            return PersistedStateStoreResult::Invalid;
        }
        for (std::size_t index = 0;
             index < size_;
             ++index) {
            auto& existing = states_[index];
            if (existing.referenceFormId ==
                    state.referenceFormId &&
                existing.definitionKey ==
                    state.definitionKey) {
                existing = state;
                return PersistedStateStoreResult::Updated;
            }
        }
        if (size_ >= states_.size()) {
            return PersistedStateStoreResult::
                CapacityExceeded;
        }
        states_[size_++] = state;
        return PersistedStateStoreResult::Inserted;
    }

    PersistedStateStoreResult PersistedStateStore::erase(
        const std::uint32_t referenceFormId,
        const std::uint64_t definitionKey) noexcept
    {
        for (std::size_t index = 0;
             index < size_;
             ++index) {
            if (states_[index].referenceFormId !=
                    referenceFormId ||
                states_[index].definitionKey !=
                    definitionKey) {
                continue;
            }
            states_[index] = states_[size_ - 1];
            states_[size_ - 1] = {};
            --size_;
            return PersistedStateStoreResult::Removed;
        }
        return PersistedStateStoreResult::NotFound;
    }

    std::size_t PersistedStateStore::eraseReference(
        const std::uint32_t referenceFormId) noexcept
    {
        std::size_t removed = 0;
        for (std::size_t index = 0;
             index < size_;) {
            if (states_[index].referenceFormId !=
                referenceFormId) {
                ++index;
                continue;
            }
            states_[index] = states_[size_ - 1];
            states_[size_ - 1] = {};
            --size_;
            ++removed;
        }
        return removed;
    }

    const PersistedMechanismState*
    PersistedStateStore::find(
        const std::uint32_t referenceFormId,
        const std::uint64_t definitionKey) const noexcept
    {
        for (std::size_t index = 0;
             index < size_;
             ++index) {
            const auto& state = states_[index];
            if (state.referenceFormId ==
                    referenceFormId &&
                state.definitionKey == definitionKey) {
                return &state;
            }
        }
        return nullptr;
    }

    std::span<const PersistedMechanismState>
    PersistedStateStore::states() const noexcept
    {
        return { states_.data(), size_ };
    }

    std::size_t PersistedStateStore::size() const noexcept
    {
        return size_;
    }

    void PersistedStateStore::clear() noexcept
    {
        states_ = {};
        size_ = 0;
    }
}
