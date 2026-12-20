namespace st::dsp
{

StftProcessor::StftProcessor() = default;
StftProcessor::~StftProcessor() = default;

void StftProcessor::prepare (int fftOrder, int numMainChannels, int numSideChannels)
{
    fftOrder = std::clamp (fftOrder, 6, 15);
    N = 1 << fftOrder;
    mask = N - 1;
    numMain = std::clamp (numMainChannels, 1, 2);
    numSideCh = std::clamp (numSideChannels, 0, 4);
    fft = std::make_unique<RealFft> (fftOrder);

    window.assign ((size_t) N, 0.0f);
    double sum = 0.0;
    for (int i = 0; i < N; ++i)
    {
        const double h = 0.5 - 0.5 * std::cos (2.0 * juce::MathConstants<double>::pi * i / N);   // periodic Hann
        window[(size_t) i] = (float) std::sqrt (h);
        sum += window[(size_t) i];
    }
    sineNorm = (float) (2.0 / sum);

    auto alloc = [] (std::vector<std::vector<float>>& v, int count, size_t size) { v.assign ((size_t) count, std::vector<float> (size, 0.0f)); };
    alloc (mainIn, numMain, (size_t) N);
    alloc (mainOut, numMain, (size_t) N);
    alloc (sideIn, numSideCh, (size_t) N);
    alloc (mainWork, numMain, (size_t) N + 2);
    alloc (sideWork, numSideCh, (size_t) N + 2);
    frame.assign ((size_t) N, 0.0f);
    reset();
}

void StftProcessor::release()
{
    fft.reset();
    N = mask = numMain = numSideCh = writePos = hopCount = 0;
    window = {};
    frame = {};
    mainIn = mainOut = sideIn = mainWork = sideWork = {};
}

void StftProcessor::reset() noexcept
{
    for (auto* v : { &mainIn, &mainOut, &sideIn, &mainWork, &sideWork })
        for (auto& b : *v) std::fill (b.begin(), b.end(), 0.0f);
    writePos = 0;
    hopCount = 0;
    sideReady.fill (false);
}

void StftProcessor::analyse (const std::vector<float>& ring, std::vector<float>& spectrum) noexcept
{
    // the oldest sample sits at writePos
    const int n1 = N - writePos;
    const float* r = ring.data() + writePos;
    const float* w = window.data();
    for (int j = 0; j < n1; ++j) frame[(size_t) j] = r[j] * w[j];
    r = ring.data() - n1;
    for (int j = n1; j < N; ++j) frame[(size_t) j] = r[j] * w[j];
    fft->forwardPairs (frame.data(), spectrum.data());
}

void StftProcessor::synthesise (const std::vector<float>& spectrum, std::vector<float>& ring) noexcept
{
    // sqrt-Hann analysis x synthesis = Hann; Hann frames at hop N/4 sum to 2.
    constexpr float overlapScale = 0.5f;
    fft->inversePairs (spectrum.data(), frame.data());   // normalised by 1/N

    const int n1 = N - writePos;
    float* r = ring.data() + writePos;
    const float* w = window.data();
    for (int j = 0; j < n1; ++j) r[j] += frame[(size_t) j] * w[j] * overlapScale;
    r = ring.data() - n1;
    for (int j = n1; j < N; ++j) r[j] += frame[(size_t) j] * w[j] * overlapScale;
}

} // namespace st::dsp
