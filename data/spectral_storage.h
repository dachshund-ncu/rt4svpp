#ifndef RT4SV_SPECTRAL_STORAGE_H
#define RT4SV_SPECTRAL_STORAGE_H

#include "storage_policy.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <initializer_list>
#include <memory>
#include <limits>
#include <stdexcept>
#include <variant>
#include <type_traits>
#include <utility>
#include <vector>

// A native row owns stored samples or an exact Stokes view of an immutable
// circular snapshot. Copies and moves preserve the snapshot, including when
// the originating observation is replaced. Edits detach shared storage.
class SampleRow
{
    template<class T>
    using Buffer = std::shared_ptr<std::vector<T>>;
    using Stored = std::variant<Buffer<double>, Buffer<float>>;

    struct CircularSources
    {
        Stored left, right;
        std::size_t count;
    };

    struct Derived
    {
        std::shared_ptr<const CircularSources> sources;
        bool circular;
    };

    template<bool Circular, bool Wide = true>
    static double stokesSample(double left, double right)
    {
        const double combined = Circular ? right - left : left + right;
        const double sample = combined / 2.;
        if constexpr (Wide) {
            // In the subnormal range halving may round. Preserve the eager
            // Float64 rounding boundary even when a caller contracts an
            // ensuing multiply-add. Promoted Float32 inputs cannot reach it.
            if (combined != 0. && std::abs(combined) < 2. * std::numeric_limits<double>::min()) {
                volatile double rounded = sample;
                return rounded;
            }
        }
        return sample;
    }

    template<bool Circular, class Left, class Right>
    struct StokesSamples
    {
        const Left* left;
        const Right* right;
        std::size_t count;

        std::size_t size() const { return count; }
        double operator[](std::size_t index) const
        {
            constexpr bool wide = !std::is_same_v<std::remove_cv_t<Left>, float> ||
                                  !std::is_same_v<std::remove_cv_t<Right>, float>;
            return stokesSample<Circular, wide>(left[index], right[index]);
        }
    };

    template<class T>
    static const std::vector<T>& values(const Buffer<T>& buffer)
    {
        static const std::vector<T> empty;
        return buffer ? *buffer : empty;
    }

    static double nativeSample(const Stored& row, std::size_t index)
    {
        if (const auto* doubles = std::get_if<Buffer<double>>(&row))
            return (**doubles)[index];
        return (*std::get<Buffer<float>>(row))[index];
    }

    // Dispatch the widths and Stokes operation before invoking a traversal.
    template<class Function>
    static decltype(auto) visitDerived(const Derived& row, Function&& function)
    {
        const auto& sources = *row.sources;
        return std::visit([&](const auto& left, const auto& right) -> decltype(auto) {
            const auto* l = values(left).data();
            const auto* r = values(right).data();
            using Left = std::remove_pointer_t<decltype(l)>;
            using Right = std::remove_pointer_t<decltype(r)>;
            if (row.circular)
                return function(StokesSamples<true, Left, Right>{l, r, sources.count});
            return function(StokesSamples<false, Left, Right>{l, r, sources.count});
        }, sources.left, sources.right);
    }

public:
    SampleRow() = default;
    SampleRow(std::vector<double> samples)
        : storage_(Stored{std::make_shared<std::vector<double>>(std::move(samples))}) {}
    explicit SampleRow(std::vector<float> samples)
        : storage_(Stored{std::make_shared<std::vector<float>>(std::move(samples))}) {}
    SampleRow(std::initializer_list<double> samples) : SampleRow(std::vector<double>(samples)) {}

    template<class Function>
    static decltype(auto) visitStoredPair(const SampleRow& left, const SampleRow& right,
                                          Function&& function)
    {
        return std::visit([&](const auto& l, const auto& r) -> decltype(auto) {
            return function(values(l), values(r));
        }, std::get<Stored>(left.storage_), std::get<Stored>(right.storage_));
    }

    // Only explicit scientific rederivation can create a Stokes dependency.
    static std::array<SampleRow, 2> stokes(const SampleRow& left, const SampleRow& right,
                                          ExactStorage mode = ExactStorage::Lazy)
    {
        const auto* l = std::get_if<Stored>(&left.storage_);
        const auto* r = std::get_if<Stored>(&right.storage_);
        if (!l || !r || left.size() != right.size())
            throw std::invalid_argument("Stokes derivation requires matching stored circular rows.");
        if (mode == ExactStorage::Full) {
            std::vector<double> intensity(left.size()), circular(left.size());
            visitStoredPair(left, right, [&](const auto& lh, const auto& rh) {
                for (std::size_t channel = 0; channel < lh.size(); ++channel) {
                    const double lhc = lh[channel];
                    const double rhc = rh[channel];
                    // The vector store establishes the Float64 rounding boundary.
                    intensity[channel] = stokesSample<false, false>(lhc, rhc);
                    circular[channel] = stokesSample<true, false>(lhc, rhc);
                }
            });
            return {SampleRow(std::move(intensity)), SampleRow(std::move(circular))};
        }
        auto sources = std::make_shared<const CircularSources>(CircularSources{*l, *r, left.size()});
        return {SampleRow(Derived{sources, false}), SampleRow(Derived{std::move(sources), true})};
    }

    // The visitor's indexed row is borrowed for this call. Values are
    // authoritative doubles after promotion, including on derived rows.
    template<class Function>
    decltype(auto) visit(Function&& function) const
    {
        if (const auto* row = std::get_if<Stored>(&storage_))
            return std::visit([&](const auto& buffer) -> decltype(auto) {
                return function(values(buffer));
            }, *row);
        const auto& derived = std::get<Derived>(storage_);
        if (!derived.sources)
            return function(values(Buffer<double>{}));
        return visitDerived(derived, std::forward<Function>(function));
    }

    std::size_t size() const
    {
        if (const auto* row = std::get_if<Stored>(&storage_))
            return std::visit([](const auto& buffer) { return buffer ? buffer->size() : 0; }, *row);
        const auto& sources = std::get<Derived>(storage_).sources;
        return sources ? sources->count : 0;
    }

    double operator[](std::size_t index) const
    {
        if (const auto* row = std::get_if<Stored>(&storage_))
            return nativeSample(*row, index);
        const auto& derived = std::get<Derived>(storage_);
        const double left = nativeSample(derived.sources->left, index);
        const double right = nativeSample(derived.sources->right, index);
        return derived.circular ? stokesSample<true>(left, right) : stokesSample<false>(left, right);
    }

    bool isDerived() const { return std::holds_alternative<Derived>(storage_); }
    bool compact() const
    {
        const auto* row = std::get_if<Stored>(&storage_);
        return row && std::holds_alternative<Buffer<float>>(*row);
    }

    // With two current Float32 sources, validating the circular rows also
    // validates this row. Promoted finite floats cannot overflow in Stokes
    // arithmetic. A frozen snapshot or a Float64 source needs its own scan.
    bool derivesFromCompact(const SampleRow& left, const SampleRow& right) const
    {
        const auto* derived = std::get_if<Derived>(&storage_);
        if (!derived || !derived->sources || !left.compact() || !right.compact())
            return false;
        return derived->sources->left == std::get<Stored>(left.storage_) &&
               derived->sources->right == std::get<Stored>(right.storage_);
    }


    struct BufferAccounting {
        const void* identity = nullptr;
        std::size_t bytes = 0;
    };

    BufferAccounting storedBuffer() const
    {
        const auto* row = std::get_if<Stored>(&storage_);
        return row ? account(*row) : BufferAccounting{};
    }

    std::array<BufferAccounting, 2> sourceBuffers() const
    {
        const auto* row = std::get_if<Derived>(&storage_);
        if (!row || !row->sources) return {};
        return {account(row->sources->left), account(row->sources->right)};
    }

    std::size_t storageBytes() const { return storedBuffer().bytes; }

    // Caller owns the contiguous chunk and controls its size and lifetime.
    void copyTo(std::size_t first, std::size_t count, double* destination) const
    {
        if (first > size() || count > size() - first)
            throw std::out_of_range("Sample chunk exceeds the native row.");
        visit([&](const auto& row) {
            for (std::size_t i = 0; i < count; ++i)
                destination[i] = row[first + i];
        });
    }

    // Only the edited row is promoted or materialized. Keep the mutable
    // borrow within the call so derived views never observe a later write.
    template<class Function>
    void edit(Function&& function)
    {
        function(writable());
    }

    void materialize() { writable(); }

    void compactIfExact()
    {
        if (compact() || isDerived()) return;
        const auto& row = values(std::get<Buffer<double>>(std::get<Stored>(storage_)));
        // Scaled FITS E columns may have physical values that no longer fit
        // exactly in Float32. Do not narrow such samples.
        if (!std::all_of(row.begin(), row.end(), [](double value) {
                if (!std::isfinite(value) || std::abs(value) > std::numeric_limits<float>::max()) return false;
                const auto narrowed = static_cast<float>(value);
                return static_cast<double>(narrowed) == value;
            }))
            return;
        *this = SampleRow(std::vector<float>(row.begin(), row.end()));
    }

    void pop_back() { edit([](auto& row) { row.pop_back(); }); }

    bool operator==(const SampleRow& other) const
    {
        if (size() != other.size()) return false;
        return visit([&](const auto& left) {
            return other.visit([&](const auto& right) {
                for (std::size_t i = 0; i < left.size(); ++i)
                    if (left[i] != right[i]) return false;
                return true;
            });
        });
    }

    bool operator!=(const SampleRow& other) const { return !(*this == other); }

private:
    static BufferAccounting account(const Stored& stored)
    {
        return std::visit([](const auto& buffer) {
            const auto& samples = values(buffer);
            return BufferAccounting{buffer.get(),
                samples.capacity() * sizeof(typename std::decay_t<decltype(samples)>::value_type)};
        }, stored);
    }

    explicit SampleRow(Derived row) : storage_(std::move(row)) {}

    std::vector<double>& writable()
    {
        auto* stored = std::get_if<Stored>(&storage_);
        auto* doubles = stored ? std::get_if<Buffer<double>>(stored) : nullptr;
        if (doubles && doubles->unique())
            return **doubles;

        auto buffer = std::make_shared<std::vector<double>>();
        if (stored) {
            std::visit([&](const auto& input) {
                const auto& row = values(input);
                buffer->assign(row.begin(), row.end());
            }, *stored);
        } else {
            buffer->resize(size());
            copyTo(0, buffer->size(), buffer->data());
        }
        storage_ = Stored{buffer};
        return *buffer;
    }

    std::variant<Stored, Derived> storage_;
};

// Immutable coordinate grids may share backing storage only when their
// actual calculated double values are identical, not merely compatible.
class SharedAxis
{
public:
    SharedAxis() = default;
    SharedAxis(std::vector<double> axis)
        : storage_(std::make_shared<const std::vector<double>>(std::move(axis))) {}
    SharedAxis(std::initializer_list<double> axis) : SharedAxis(std::vector<double>(axis)) {}
    const std::vector<double>& values() const
    {
        static const std::vector<double> empty;
        return storage_ ? *storage_ : empty;
    }
    operator const std::vector<double>&() const { return values(); }
    std::size_t size() const { return values().size(); }
    double operator[](std::size_t index) const { return values()[index]; }
    double front() const { return values().front(); }
    double back() const { return values().back(); }
    auto begin() const { return values().begin(); }
    auto end() const { return values().end(); }
    bool operator==(const SharedAxis& other) const
    {
        return storage_ == other.storage_ || values() == other.values();
    }
    bool operator!=(const SharedAxis& other) const { return !(*this == other); }
private:
    std::shared_ptr<const std::vector<double>> storage_;
};

#endif
