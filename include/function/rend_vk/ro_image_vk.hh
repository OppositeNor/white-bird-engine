/* Copyright 2025 OppositeNor

   Licensed under the Apache License, Version 2.0 (the "License");
   you may not use this file except in compliance with the License.
   You may obtain a copy of the License at

       http://www.apache.org/licenses/LICENSE-2.0

   Unless required by applicable law or agreed to in writing, software
   distributed under the License is distributed on an "AS IS" BASIS,
   WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
   See the License for the specific language governing permissions and
   limitations under the License.
*/
#ifndef WBE_FILE_RO_IMAGE_VK_HH
#define WBE_FILE_RO_IMAGE_VK_HH

#include "core/core_utils.hh"
#include "core/memory/reference_strong.hh"
#include "core/memory/unique.hh"
#include "core/reflection/reflection_defs.hh"
#include "function/rend_vk/device_memory_vk.hh"
#include "function/rend_vk/i_bindable_rend_resource_vk.hh"
#include "function/render/ro_image.hh"
#include "function/rend_vk/ktx_vulkan_adapter.hh"
#include "function/rend_vk/rend_context_vk.hh"
#include "function/rend_vk/ro_buffer_vk.hh"
#include "glm/ext/vector_uint2.hpp"
#include "glm/ext/vector_uint3.hpp"
#include "utils/utils.hh"
#include <cstddef>
#include <cstdint>
#include <future>
#include <set>
#include <span>
#include <utility>
#include <vector>
#include <string_view>
#include <vulkan/vulkan_core.h>
namespace WhiteBirdEngine {

class ROImageViewVK;

class ROImageVK;

/**
 * @struct ImageDescVK
 * @brief Image creation configuration and fluent builder.
 *
 * Copyable and movable value configuration; no Vulkan resource is owned by this description.
 */
struct ImageDescVK {
    friend ROImageVK;
    /**
     * @brief Format used for the depth attachment of a spot light shadow map.
     */
    static constexpr VkFormat SHADOW_MAP_DEPTH_FORMAT = VK_FORMAT_D32_SFLOAT;
    /**
     * @brief Format used for the color attachment that accompanies a spot
     * light shadow map.
     */
    static constexpr VkFormat SHADOW_MAP_COLOR_FORMAT = VK_FORMAT_R8_UNORM;
    /**
     * @brief Image type.
     */
    Required<VkImageType> image_type;
    /**
     * @brief Image format.
     */
    Required<VkFormat> format;
    /**
     * @brief Image extent.
     */
    Required<VkExtent3D> extent;
    /**
     * @brief Mipmap level.
     */
    uint32_t mipmap_level = 1;
    /**
     * @brief Number of layers.
     */
    uint32_t layers_count = 1;
    /**
     * @brief Image usages.
     */
    Required<VkImageUsageFlags> usage;
    /**
     * @brief The queue families this image will be used in. If not set, it will set to
     * all queue families used in the graphics renderer.
     */
    std::set<uint32_t> queue_families;

    /**
     * @brief Set the image type.
     */
    ImageDescVK& set_image_type(VkImageType p_image_type);
    /**
     * @brief Set the format.
     */
    ImageDescVK& set_format(VkFormat p_format);
    /**
     * @brief Set the image extent.
     */
    ImageDescVK& set_extent(VkExtent3D p_extent);
    /**
     * @brief Set the mipmap level.
     */
    ImageDescVK& set_mipmap_level(uint32_t p_mipmap_level);
    /**
     * @brief Set the number of layers of the image.
     */
    ImageDescVK& set_layers(uint32_t p_layers_count);
    /**
     * @brief Set the image usage.
     */
    ImageDescVK& set_usage(VkImageUsageFlags p_usage);
    /**
     * @brief Set the queue families.
     */
    ImageDescVK& set_queue_families(const std::set<uint32_t>& p_queue_families);
    /**
     * @brief Configure the required properties of a two-dimensional image.
     *
     * @param p_format Image format.
     * @param p_extent Image width and height. The depth is set to one.
     * @param p_usage Image usage flags.
     * @return *this.
     */
    ImageDescVK& set_properties_2d(VkFormat p_format, VkExtent2D p_extent, VkImageUsageFlags p_usage);
    /**
     * @brief Make a 2D image.
     */
    ImageDescVK& image_2d(glm::uvec2 p_size);
    /**
     * @brief Make a 2D image.
     */
    ImageDescVK& image_2d(VkExtent2D p_extent);
    /**
     * @brief Make a 3D image.
     */
    ImageDescVK& image_3d(glm::uvec3 p_size);
    /**
     * @brief Make a 3D image.
     */
    ImageDescVK& image_3d(VkExtent3D p_extent);
    /**
     * @brief Make an RGB image with each element 8 bit wide.
     */
    ImageDescVK& rgb();
    /**
     * @brief Make an SRGB image with each element 8 bit wide.
     */
    ImageDescVK& srgb();
    /**
     * @brief Make an RGBA image with each element 8 bit wide.
     */
    ImageDescVK& rgba();
    /**
     * @brief Make an SRGBA image with each element 8 bit wide.
     */
    ImageDescVK& srgba();
    /**
     * @brief Make an RGB HDR image with each element 32 bit wide.
     */
    ImageDescVK& rgb_hdr();
    /**
     * @brief Make an RGBA HDR image with each element 32 bit wide.
     */
    ImageDescVK& rgba_hdr();

    /**
     * @brief Create a copyable owning reference on the rendering thread using the renderer context.
     */
    Ref<ROImageVK> create_ref(const RendContextVK* p_rend_data) const;

    /**
     * @brief Create a move-only owner on the rendering thread using the renderer allocator.
     */
    Unique<ROImageVK> create_unique(const RendContextVK* p_rend_data) const;
};

/**
 * @struct ImageAliasDescVK
 * @brief Configuration for an image bound to shared existing device memory.
 *
 * Copyable and movable; copies share the retained device-memory reference and moves transfer it. This description does not
 * allocate a Vulkan resource.
 */
struct ImageAliasDescVK {
    /**
     * @brief Image configuration.
     */
    ImageDescVK image;
    /**
     * @brief Memory the image is bound to.
     */
    Ref<DeviceMemoryVK> memory;
    /**
     * @brief Offset of the image inside the memory allocation.
     */
    VkDeviceSize offset = 0;

    /**
     * @brief Set the image configuration.
     * @param p_image The image configuration.
     * @return *this.
     */
    ImageAliasDescVK& set_image(const ImageDescVK& p_image) {
        image = p_image;
        return *this;
    }

    /**
     * @brief Set the memory the image aliases.
     * @param p_memory The memory.
     * @param p_offset Offset of the image inside the memory allocation.
     * @return *this.
     */
    ImageAliasDescVK& set_memory(Ref<DeviceMemoryVK> p_memory, VkDeviceSize p_offset = 0) {
        memory = std::move(p_memory);
        offset = p_offset;
        return *this;
    }

    /**
     * @brief Create a copyable owning reference on the rendering thread using the renderer context.
     */
    Ref<ROImageVK> create_ref(const RendContextVK* p_rend_data) const;

    /**
     * @brief Create a move-only owner on the rendering thread using the renderer allocator.
     */
    Unique<ROImageVK> create_unique(const RendContextVK* p_rend_data) const;
};

/**
 * @class ROImageVK
 * @brief Image.
 *
 */
class WBE_META(WBE_REND_OBJECT) ROImageVK final : public ROImage, public IBindableRendResourceVK {
    friend class RendererVK;

public:
    /**
     * @brief Create a shared view matching this image's type, format, aspects, mip levels, and array layers.
     *
     * Uses identity component mapping. Each call creates a separate view on the rendering thread and retains this image.
     * @return An owning reference allocated with the renderer's allocator.
     * @throws std::runtime_error If this image is not owned by a Ref, its format is unavailable, or view creation fails.
     */
    Ref<ROImageViewVK> get_image_view_ref() const;

    /**
     * @brief Create a shared image view on the rendering thread, retaining this image until the view is destroyed.
     *
     * Each call creates a separate view.
     *
     * @param p_view_type View type.
     * @param p_format View format.
     * @param p_subresource_range Viewed subresources. A zero aspect mask inherits the image's aspects;
     * VK_REMAINING_MIP_LEVELS and VK_REMAINING_ARRAY_LAYERS cover the remaining levels and layers.
     * @param p_components Component mapping.
     * @return A copyable owning reference allocated with the renderer's allocator.
     * @throws std::runtime_error If this image is not owned by a Ref, the format is unavailable,
     * the subresource range is invalid, or view creation fails.
     */
    Ref<ROImageViewVK> get_image_view_ref(VkImageViewType p_view_type,
        VkFormat p_format,
        VkImageSubresourceRange p_subresource_range,
        VkComponentMapping p_components) const;

    /**
     * @brief Compatibility name for ImageDescVK.
     */
    using Builder = ImageDescVK;

    /**
     * @brief Compatibility name for ImageAliasDescVK.
     */
    using AliasBuilder = ImageAliasDescVK;

    ROImageVK() = delete;
    virtual ~ROImageVK() override;
    ROImageVK(const ROImageVK&) = delete;
    ROImageVK(ROImageVK&&) noexcept = delete;
    ROImageVK& operator=(const ROImageVK&) = delete;
    ROImageVK& operator=(ROImageVK&&) noexcept = delete;

    virtual TypeID get_type_uuid() const override;

    /**
     * @brief Constructor. Allocates a device-local device memory for the image and binds it.
     *
     * @param p_rend_data The renderer-owned context.
     * @param p_builder Configuration builder.
     */
    ROImageVK(const RendContextVK* p_rend_data, const Builder& p_builder);

    /**
     * @brief Constructor. Binds the image to existing device memory as an alias.
     *
     * @param p_rend_data The renderer-owned context.
     * @param p_builder Alias configuration builder.
     * @throws std::runtime_error If the memory is null or cannot hold the image at the offset.
     */
    ROImageVK(const RendContextVK* p_rend_data, const AliasBuilder& p_builder);

    /**
     * @brief Constructor for swap chain images. This image will not manually
     * allocate memory, and will not deallocate memory when destroyed.
     *
     * @param p_rend_data The renderer-owned context.
     * @param p_image The vulkan image instance.
     */
    ROImageVK(const RendContextVK* p_rend_data, VkImage p_image, VkImageLayout p_init_image_layout);

    /**
     * @brief Adopt a Vulkan image and device-memory allocation created by libktx.
     *
     * The image is destroyed with ktxVulkanTexture_Destruct after the configured frames in flight.
     *
     * @param p_rend_data The renderer-owned context.
     * @param p_texture The libktx texture allocation whose ownership is transferred to this object.
     */
    ROImageVK(const RendContextVK* p_rend_data, ktxVulkanTexture p_texture);

    /**
     * @brief Get image instance.
     *
     * @return The image instance.
     */
    VkImage get_image() const {
        return exposed_fields.image;
    }

    /**
     * @brief Acquire the device memory the image is bound to, for example to alias another resource onto it.
     *
     * Swap-chain and libktx images do not use a DeviceMemoryVK and return null.
     *
     * @return The device memory, or null.
     */
    Ref<DeviceMemoryVK> get_memory() const {
        return memory;
    }

    /**
     * @brief Update the tracked layout after a barrier transition is recorded.
     *
     * @param p_layout Layout the image is in after the recorded transition.
     */
    void update_tracked_layout(VkImageLayout p_layout) {
        exposed_fields.image_layout = p_layout;
    }

    /**
     * @brief Set the data of the image immediately. This function has to be
     * called within a scope of recording command buffer.
     *
     * @param p_command_buffer The command buffer to record the image transfer.
     * @param p_data The buffer to get data from.
     * @param p_region_info The region info of the src buffer and the dst image.
     */
    void set_image_data_immediate(VkCommandBuffer p_command_buffer, Ref<ROBufferVK> p_data, VkBufferImageCopy p_region_info);

    /**
     * @brief Acquire every mip level and array layer as tightly packed CPU bytes.
     *
     * The copy is registered with the renderer and a worker waits on its completion fense. Mip levels are concatenated from
     * largest to smallest, with every layer of a mip stored contiguously. The returned future and this image must finish
     * before renderer shutdown. Multiplanar and combined depth-stencil formats are not supported.
     *
     * @return A future containing the linear image bytes.
     * @throws std::runtime_error if the image cannot be copied or no engine worker is available.
     */
    std::future<std::vector<uint8_t>> acquire_image_content() const;

    /**
     * @brief Acquire every mip level and array layer into caller-owned storage.
     *
     * The destination receives the same tightly packed byte sequence as acquire_image_content(). The destination storage and
     * this image must remain alive until the returned future completes.
     *
     * @param p_destination CPU storage that receives the image bytes.
     * @return A future completed after the destination has been populated.
     * @throws std::runtime_error If the destination is too small, the image cannot be copied, or no engine worker is available.
     */
    std::future<void> acquire_image_content(std::span<uint8_t> p_destination) const;

    /**
     * @brief Get the number of bytes acquire_image_content() produces for this image.
     *
     * @return The tightly packed byte size of every mip level and array layer.
     * @throws std::runtime_error If the image cannot be acquired.
     */
    size_t get_content_size() const;

    struct ExposedFields {
        /**
         * @brief The image instance.
         */
        VkImage image = VK_NULL_HANDLE;
        /**
         * @brief Is this a image for the swap chain.
         */
        bool is_swap_chain_image = false;
        /**
         * @brief Device-memory handle containing the image allocation.
         *
         * This handle is exposed for introspection only and must not be freed or rebound directly.
         */
        VkDeviceMemory image_memory = VK_NULL_HANDLE;
        /**
         * @brief The queue families the image is shared between.
         */
        std::set<uint32_t> queue_families;
        /**
         * @brief The image's current layout after all pending transitions.
         */
        VkImageLayout image_layout = VK_IMAGE_LAYOUT_UNDEFINED;
        /** Format reported by the image creator, when available. */
        VkFormat format = VK_FORMAT_UNDEFINED;
        /** Image extent reported by the image creator, when available. */
        VkExtent3D extent{};
        /** Default view type for the complete image. */
        VkImageViewType view_type = VK_IMAGE_VIEW_TYPE_2D;
        /** Number of mip levels in the image. */
        uint32_t mipmap_levels = 1;
        /** Number of array layers in the image. */
        uint32_t layers_count = 1;
        /** Usage flags supplied when the image was created or adopted. */
        VkImageUsageFlags usage = 0;
    };

    /**
     * @brief Get the exposed fields.
     *
     * @return The exposed fields.
     */
    const ExposedFields& fields() const {
        return exposed_fields;
    }

    /**
     * @brief Import this object under p_resource_id.
     * @throws std::runtime_error If the object was not created with make_ref() or p_resource_id is empty.
     */
    virtual void bind(RendGraphDescVK& p_graph, std::string_view p_resource_id) const override;
protected:
    virtual void apply_debug_name(std::string_view p_name) override;

private:
    enum class Ownership {
        DEVICE_MEMORY,
        KTX,
        SWAP_CHAIN,
    };

    const RendContextVK* rend_data = nullptr;
    ExposedFields exposed_fields{};
    Ref<DeviceMemoryVK> memory;
    ktxVulkanTexture ktx_texture{};
    Ownership ownership = Ownership::DEVICE_MEMORY;

    void create_image(const Builder& p_builder, Ref<DeviceMemoryVK> p_alias_memory, VkDeviceSize p_alias_offset);
};
} // namespace WhiteBirdEngine

#endif
