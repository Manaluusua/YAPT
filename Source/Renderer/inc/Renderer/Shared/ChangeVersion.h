#pragma once

#include <stdint.h>

namespace YAPT
{
	//consumers compare against the last value they saw, so changes are not missed when a consumer skips frames
	//deltaBase is the version the current created/modified/destroyed lists start from
	struct ChangeVersion
	{
		uint64_t current = 0;
		uint64_t deltaBase = 0;

		void commit(bool changed)
		{
			deltaBase = current;
			if (changed)
			{
				++current;
			}
		}
	};
}
