#pragma once

#include <stdint.h>
#include <stddef.h>

namespace YAPT
{
	typedef void(*JobFunc)(void*);

	struct JobHandle
	{
		uint32_t index = uint32_t(-1);
		uint32_t generation = 0;

		bool isValid() const { return index != uint32_t(-1); }
	};

	//what other modules see of the job system; the implementation (and its state) stays in the module that owns it
	class JobScheduler
	{
	public:
		virtual JobHandle submit(JobFunc func, void* userData, const JobHandle* dependencies = nullptr, size_t numDependencies = 0) = 0;
		virtual void wait(JobHandle job) = 0;

		JobHandle combineDependencies(const JobHandle* dependencies, size_t numDependencies)
		{
			return submit(nullptr, nullptr, dependencies, numDependencies);
		}

	protected:
		~JobScheduler() {}
	};
}
