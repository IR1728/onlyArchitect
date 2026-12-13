#pragma once

#include <vector>
#include <memory>
#include <string>
#include <algorithm>
#include <stdexcept>
#include <functional>

namespace ea {

template <typename T>
class Collection {
public:
    using ItemPtr = std::shared_ptr<T>;
    using FactoryFunc = std::function<ItemPtr(const std::string& name, const std::string& type)>;
    using DeleterFunc = std::function<void(ItemPtr item)>;

    Collection() = default;

    explicit Collection(FactoryFunc factory, DeleterFunc deleter = nullptr)
        : m_factory(std::move(factory)), m_deleter(std::move(deleter)) {}

    // Indexed collection helpers (int-backed to avoid 16-bit short overflow on >32k models)
    int Count() const noexcept {
        return static_cast<int>(m_items.size());
    }

    ItemPtr GetAt(int index) const {
        if (index < 0 || static_cast<size_t>(index) >= m_items.size()) {
            return nullptr;
        }
        return m_items[static_cast<size_t>(index)];
    }

    ItemPtr GetByName(const std::string& name) const {
        for (const auto& item : m_items) {
            if constexpr (requires(T t) { { t.GetName() } -> std::convertible_to<std::string>; }) {
                if (item && item->GetName() == name) {
                    return item;
                }
            }
        }
        return nullptr;
    }

    ItemPtr AddNew(const std::string& name = "", const std::string& type = "") {
        ItemPtr item;
        if (m_factory) {
            item = m_factory(name, type);
        } else {
            item = std::make_shared<T>();
            if constexpr (requires(T t) { t.SetName(name); }) {
                item->SetName(name);
            }
        }
        m_items.push_back(item);
        return item;
    }

    void Delete(int index) {
        if (index >= 0 && static_cast<size_t>(index) < m_items.size()) {
            auto it = m_items.begin() + index;
            if (m_deleter && *it) {
                m_deleter(*it);
            }
            m_items.erase(it);
        }
    }

    void DeleteAt(int index, const std::string& /*destination*/) {
        Delete(index);
    }

    void Refresh() {
        // Can be customized if hooked to a database reload callback
    }

    // Direct collection management
    void AddExisting(ItemPtr item) {
        if (item) {
            m_items.push_back(std::move(item));
        }
    }

    void Clear() noexcept {
        m_items.clear();
    }

    // Modern C++ standard iterator support
    auto begin() noexcept { return m_items.begin(); }
    auto end() noexcept { return m_items.end(); }
    auto begin() const noexcept { return m_items.begin(); }
    auto end() const noexcept { return m_items.end(); }
    auto cbegin() const noexcept { return m_items.cbegin(); }
    auto cend() const noexcept { return m_items.cend(); }

    size_t size() const noexcept { return m_items.size(); }
    bool empty() const noexcept { return m_items.empty(); }

    // By reference: reading an item must not cost an atomic ref-count increment/decrement pair
    // (Pikus, "The Art of Writing Efficient Programs", ch. 9). Out of range gives an empty pointer.
    const ItemPtr& operator[](size_t index) const noexcept {
        static const ItemPtr kNone;
        return index < m_items.size() ? m_items[index] : kNone;
    }

private:
    std::vector<ItemPtr> m_items;
    FactoryFunc m_factory;
    DeleterFunc m_deleter;
};

} // namespace ea
