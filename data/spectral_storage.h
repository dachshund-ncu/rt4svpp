#ifndef RT4SV_SPECTRAL_STORAGE_H
#define RT4SV_SPECTRAL_STORAGE_H

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <memory>
#include <limits>
#include <variant>
#include <type_traits>
#include <utility>
#include <vector>

// Scientific rows retain doubles unless the native input type permits a
// lossless compact representation. Read access always yields physical doubles.
class SampleRow
{
public:
    SampleRow() = default;
    SampleRow(std::vector<double> samples) : storage_(std::move(samples)) {}
    explicit SampleRow(std::vector<float> nativeSamples) : storage_(std::move(nativeSamples)) {}
    SampleRow(std::initializer_list<double> samples) : storage_(std::vector<double>(samples)) {}

    template<typename Function>
    decltype(auto) visit(Function&& function) const
    {
        return std::visit(std::forward<Function>(function), storage_);
    }
    std::size_t size() const { return visit([](const auto& row) { return row.size(); }); }
    double operator[](std::size_t index) const
    {
        if (const auto* row = std::get_if<std::vector<double>>(&storage_))
            return (*row)[index];
        return std::get<std::vector<float>>(storage_)[index];
    }
    bool compact() const { return std::holds_alternative<std::vector<float>>(storage_); }
    std::size_t storageBytes() const
    {
        return visit([](const auto& row) { return row.capacity() * sizeof(typename std::decay_t<decltype(row)>::value_type); });
    }
    // Edits, including calibration, promote only their affected rows. Derived
    // Stokes and native Float64 are never narrowed.
    std::vector<double>& writable()
    {
        if (compact()) {
            const auto& row = std::get<std::vector<float>>(storage_);
            storage_ = std::vector<double>(row.begin(), row.end());
        }
        return std::get<std::vector<double>>(storage_);
    }
    void compactIfExact()
    {
        if (compact()) return;
        const auto& row = std::get<std::vector<double>>(storage_);
        // Scaled FITS E columns may have physical values that no longer fit
        // exactly in Float32. Do not narrow such samples.
        if (!std::all_of(row.begin(), row.end(), [](double value) {
                if (!std::isfinite(value) || std::abs(value) > std::numeric_limits<float>::max()) return false;
                const auto narrowed = static_cast<float>(value);
                return static_cast<double>(narrowed) == value;
            }))
            return;
        storage_ = std::vector<float>(row.begin(), row.end());
    }
    void pop_back() { writable().pop_back(); }
    bool operator==(const SampleRow& other) const
    {
        if (size() != other.size()) return false;
        for (std::size_t i = 0; i < size(); ++i)
            if ((*this)[i] != other[i]) return false;
        return true;
    }
    bool operator!=(const SampleRow& other) const { return !(*this == other); }

private:
    std::variant<std::vector<double>, std::vector<float>> storage_;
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
