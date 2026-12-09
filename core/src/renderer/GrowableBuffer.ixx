module;

#include<array>
#include <string>

#include <SDL3/SDL_gpu.h>

export module GrowableBuffer;

import Logger;

export struct GrowableGPUBuffer {

	SDL_GPUBuffer* buffer = { nullptr };
	SDL_GPUTransferBuffer* transferBuffer{ nullptr };
	size_t capacity {};      // bytes currently allocated on GPU
	Uint32 usage{};
	std::array<char, 32> name{}; // name for logging

	GrowableGPUBuffer(std::string nameString, size_t usage)
		:usage(usage) {

		for (int i = 0; i < 32; i++) {

			if (i >= nameString.size())
				return;

			name[i] = nameString[i];
		}
	}



	bool grow(SDL_GPUDevice* device, size_t size) {

		release(device);

		// Grow with headroom (e.g. 1.5x) to reduce future reallocations
		size_t newCapacity = size + size / 2;

		//Create  the GPU buffer
		SDL_GPUBufferCreateInfo info = {};
		info.usage = usage;
		info.size = (Uint32)newCapacity;
		buffer = SDL_CreateGPUBuffer(device, &info);

		if (!buffer)
		{
			LogError(LOG_RENDER, "GrowableGPUBuffer %.32s grow failed to SDL_CreateGPUBuffer failed", name.data());
			return false;
		}

		//Create the GPU transfer buffer
		SDL_GPUTransferBufferCreateInfo transferInfo = {};
		transferInfo.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
		transferInfo.size = (Uint32)newCapacity;
		transferBuffer = SDL_CreateGPUTransferBuffer(device, &transferInfo);

		if (!transferBuffer)
		{
			LogError(LOG_RENDER, "GrowableGPUBuffer %.32s grow failed to SDL_CreateGPUTransferBuffer failed", name.data());
			release(device);
			return false;
		}

		capacity = newCapacity;
		LogDebug(LOG_RENDER, "GrowableGPUBuffer %.32s has grown to new capacity %zu", name.data(), capacity);


		return true;
	}


	bool uploadToGPU(SDL_GPUDevice* device, const void* data, size_t size) {

		if (size == 0) {
			LogError(LOG_RENDER, "GrowableGPUBuffer %.32s uploadToGPU was called with size 0", name.data());
			return false;
		}

		if (size > capacity) {
			if (!grow(device, size))
			{
				return false;
			}
		}

		void* mapped = SDL_MapGPUTransferBuffer(device, transferBuffer, true);

		if (!mapped)
		{
			LogError(LOG_RENDER, "GrowableGPUBuffer %.32s failed SDL_MapGPUTransferBuffer", name.data());
			return false;
		}

		memcpy(mapped, data, size);
		SDL_UnmapGPUTransferBuffer(device, transferBuffer);

		SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(device);
		SDL_GPUCopyPass* pass = SDL_BeginGPUCopyPass(cmd);
		SDL_GPUTransferBufferLocation src = { transferBuffer, 0 };
		SDL_GPUBufferRegion dst = { buffer, 0, (Uint32)size };
		SDL_UploadToGPUBuffer(pass, &src, &dst, true);
		SDL_EndGPUCopyPass(pass);
		SDL_SubmitGPUCommandBuffer(cmd);
		
		return true; 
	}

	void release(SDL_GPUDevice* device) {

		if (buffer) {

			SDL_ReleaseGPUBuffer(device, buffer);
			buffer = nullptr;
			capacity = 0;
		}
		if (transferBuffer) {

			SDL_ReleaseGPUTransferBuffer(device, transferBuffer);
			transferBuffer = nullptr;
		}
	}
};
