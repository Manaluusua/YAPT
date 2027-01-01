#ifndef REALTIME_PRIORITY_BUCKETS_HLSL_INCL
#define REALTIME_PRIORITY_BUCKETS_HLSL_INCL

//For work that competes for a budget per frame. Requests are counted into buckets by priority, a prefix sum gives the number of requests in
//the buckets before each one, and a request is granted if its place in the whole order is within the budget

//every lane of the wave calls it. address: in bytes
void addToCounter(RWByteAddressBuffer counters, uint address, uint value)
{
	uint sum = WaveActiveSum(value);
	if (WaveIsFirstLane() && sum != 0)
	{
		counters.InterlockedAdd(address, sum);
	}
}

//a request moves one bucket ahead every framesPerBucket frames, up to firstBucket
uint agedBucket(uint bucket, uint waitedFrames, uint framesPerBucket, uint firstBucket)
{
	return max(bucket - min(waitedFrames / framesPerBucket, bucket), firstBucket);
}

#endif
