PFN_vkVoidFunction deviceProc(const char *name){
    if(!name)return nullptr;
#define ENTRY(fn) static_assert(std::is_same_v<decltype(&fn),PFN_##fn>); \
    if(!std::strcmp(name,#fn))return reinterpret_cast<PFN_vkVoidFunction>(&fn)
    ENTRY(vkGetBufferMemoryRequirements2KHR);
    ENTRY(vkGetImageMemoryRequirements2KHR);
    ENTRY(vkGetImageSparseMemoryRequirements2KHR);
    ENTRY(vkBindBufferMemory2KHR);
    ENTRY(vkBindImageMemory2KHR);
    ENTRY(vkCreateDescriptorUpdateTemplateKHR);
    ENTRY(vkDestroyDescriptorUpdateTemplateKHR);
    ENTRY(vkUpdateDescriptorSetWithTemplateKHR);
    ENTRY(vkAllocateMemory);
    ENTRY(vkFreeMemory);
    ENTRY(vkMapMemory);
    ENTRY(vkUnmapMemory);
    ENTRY(vkInvalidateMappedMemoryRanges);
    ENTRY(vkFlushMappedMemoryRanges);
    ENTRY(vkGetDeviceMemoryCommitment);
    ENTRY(vkCreateBuffer);
    ENTRY(vkDestroyBuffer);
    ENTRY(vkGetBufferMemoryRequirements);
    ENTRY(vkBindBufferMemory);
    ENTRY(vkCreateSampler);
    ENTRY(vkDestroySampler);
    ENTRY(vkCreateDescriptorSetLayout);
    ENTRY(vkDestroyDescriptorSetLayout);
    ENTRY(vkCreateDescriptorPool);
    ENTRY(vkDestroyDescriptorPool);
    ENTRY(vkResetDescriptorPool);
    ENTRY(vkAllocateDescriptorSets);
    ENTRY(vkFreeDescriptorSets);
    ENTRY(vkUpdateDescriptorSets);
    ENTRY(vkCmdBindDescriptorSets);
    ENTRY(vkCmdCopyBufferToImage);
    ENTRY(vkCreateImage);
    ENTRY(vkDestroyImage);
    ENTRY(vkGetImageMemoryRequirements);
    ENTRY(vkBindImageMemory);
    ENTRY(vkCreateImageView);
    ENTRY(vkDestroyImageView);
    ENTRY(vkCreateRenderPass);
    ENTRY(vkDestroyRenderPass);
    ENTRY(vkGetRenderAreaGranularity);
    ENTRY(vkCreateFramebuffer);
    ENTRY(vkDestroyFramebuffer);
    ENTRY(vkCreatePipelineLayout);
    ENTRY(vkDestroyPipelineLayout);
    ENTRY(vkCreateShaderModule);
    ENTRY(vkDestroyShaderModule);
    ENTRY(vkCreateGraphicsPipelines);
    ENTRY(vkDestroyPipeline);
    ENTRY(vkCreateCommandPool);
    ENTRY(vkDestroyCommandPool);
    ENTRY(vkResetCommandPool);
    ENTRY(vkFreeCommandBuffers);
    ENTRY(vkAllocateCommandBuffers);
    ENTRY(vkResetCommandBuffer);
    ENTRY(vkBeginCommandBuffer);
    ENTRY(vkEndCommandBuffer);
    ENTRY(vkCmdPipelineBarrier);
    ENTRY(vkCmdClearColorImage);
    ENTRY(vkCmdCopyImageToBuffer);
    ENTRY(vkCmdBeginRenderPass);
    ENTRY(vkCmdEndRenderPass);
    ENTRY(vkCmdBindPipeline);
    ENTRY(vkCmdSetViewport);
    ENTRY(vkCmdSetScissor);
    ENTRY(vkCmdBindVertexBuffers);
    ENTRY(vkCmdBindIndexBuffer);
    ENTRY(vkCmdPushConstants);
    ENTRY(vkCmdDrawIndexed);
    ENTRY(vkCmdDraw);
    ENTRY(vkCmdDispatch);
    ENTRY(vkCreateComputePipelines);
#ifdef ZORN_WSI
    ENTRY(vkCreateSemaphore);
    ENTRY(vkDestroySemaphore);
#endif
    ENTRY(vkCreateFence);
    ENTRY(vkDestroyFence);
    ENTRY(vkGetFenceStatus);
    ENTRY(vkResetFences);
    ENTRY(vkWaitForFences);
    ENTRY(vkQueueSubmit);
    ENTRY(vkQueueWaitIdle);
    ENTRY(vkDeviceWaitIdle);
    return nullptr;
}
#ifdef ZORN_WSI
PFN_vkVoidFunction swapchainProc(const char *name){
    if(!name)return nullptr;
    ENTRY(vkCreateSwapchainKHR);
    ENTRY(vkDestroySwapchainKHR);
    ENTRY(vkGetSwapchainImagesKHR);
    ENTRY(vkAcquireNextImageKHR);
    ENTRY(vkQueuePresentKHR);
    return nullptr;
}
#endif
#undef ENTRY
