#pragma once
#include <vulkan/vulkan.h>
namespace uc {
// The scene pipelines of the effects path (upscaling, SMAA, ...) declare a motion and a G-buffer attachment, but most passes have neither: how such a pass is made legal.
enum class AttachmentSlots {
    none,     // not at all: no effects path on this GPU
    empty,    // VK_EXT_dynamic_rendering_unused_attachments: the slots stay empty
    filled,   // macOS, where MoltenVK lacks that extension: images that live in the GPU's tile memory only stand in for them, neither loaded nor stored
};
inline AttachmentSlots attachment_slots(VkPhysicalDevice device,const char** gap=nullptr) {
    VkPhysicalDeviceDynamicRenderingUnusedAttachmentsFeaturesEXT unused{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_UNUSED_ATTACHMENTS_FEATURES_EXT};
    VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2}; features.pNext=&unused;
    vkGetPhysicalDeviceFeatures2(device,&features);
    if(!features.features.independentBlend) { if(gap) *gap="the GPU lacks independent blending"; return AttachmentSlots::none; }
    if(unused.dynamicRenderingUnusedAttachments) return AttachmentSlots::empty;
#ifdef __APPLE__
    return AttachmentSlots::filled;
#else
    if(gap) *gap="the GPU lacks VK_EXT_dynamic_rendering_unused_attachments";
    return AttachmentSlots::none;
#endif
}
}
