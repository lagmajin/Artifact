module;
#include <array>
#include "../../../ArtifactCore/include/Define/DllExportMacro.hpp"
export module Artifact.Effect.Field;





import Utils.String.UniString;
import Property.Group;
import Memory.SharedPtr;

export namespace Artifact {
    using namespace ArtifactCore;

    enum class FieldType {
        Spherical,
        Box,
        Linear,
        Radial,
        FractalNoise,
        Solid // Constant 1.0 or 0.0
    };

    struct FieldGPUData {
        FieldType type = FieldType::Solid;
        // std430-friendly float4 slots. Unused values remain zero.
        std::array<float, 16> values{};
    };

    class LIBRARY_DLL_API ArtifactAbstractField {
    protected:
        FieldType type_;
        UniString name_;
        SharedPtr<PropertyGroup> properties_;

    public:
        ArtifactAbstractField(FieldType type, const UniString& name);
        virtual ~ArtifactAbstractField() = default;

        FieldType type() const { return type_; }
        UniString name() const { return name_; }
        void setName(const UniString& name) { name_ = name; }

        SharedPtr<PropertyGroup> properties() const { return properties_; }

        // Core evaluation: Returns influence [0.0 - 1.0] for a given 3D point in world space.
        // Used by Geometry Transforms or CPU-based evaluations.
        virtual float evaluateAt(const std::array<float, 3>& worldPos) const = 0;
        
        // Compute shader settings generation.
        // Returns the struct/buffer format needed to evaluate this field on the GPU.
        virtual FieldGPUData generateGPUData() const = 0;
    };

    typedef SharedPtr<ArtifactAbstractField> ArtifactAbstractFieldPtr;
}
