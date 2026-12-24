namespace st
{

BypassNote::BypassNote (ProcessorBase& p) : proc (p)
{
    setTooltip ("Nothing is processed. Click to switch it on again");
    setTitle ("Bypassed");
    refresh();
    startTimerHz (8);
}

void BypassNote::refresh()
{
    const auto* p = proc.getCardBypass();
    setVisible (p != nullptr && p->getValue() > 0.5f);
}

void BypassNote::mouseDown (const juce::MouseEvent& e)
{
    auto* p = proc.getCardBypass();
    if (p == nullptr || e.mods.isPopupMenu()) return;
    proc.undoManager.beginNewTransaction ("Bypass");
    p->beginChangeGesture();
    p->setValueNotifyingHost (0.0f);
    p->endChangeGesture();
    refresh();
}

void BypassNote::paint (juce::Graphics& g)
{
    const auto& t = Theme::get();
    const auto r = getLocalBounds().toFloat().reduced (0.5f);
    const bool over = isMouseOver();
    g.setColour (juce::Colours::white.withAlpha (over ? 0.13f : 0.07f));
    g.fillRoundedRectangle (r, 8.0f);
    g.setColour (juce::Colours::white.withAlpha (over ? 0.32f : 0.2f));
    g.drawRoundedRectangle (r, 8.0f, 1.0f);

    const juce::Point<float> c (r.getX() + 16.0f, r.getCentreY());
    juce::Path power;
    power.addCentredArc (c.x, c.y + 0.5f, 4.6f, 4.6f, 0.0f, 0.65f, juce::MathConstants<float>::twoPi - 0.65f, true);
    power.startNewSubPath (c.x, c.y - 5.2f);
    power.lineTo (c.x, c.y - 0.6f);
    g.setColour (t.text);
    g.strokePath (power, juce::PathStrokeType (1.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    g.setFont (fonts::semibold (12.5f));
    g.drawText ("Bypassed", r.withTrimmedLeft (28.0f), juce::Justification::centredLeft, false);
}

} // namespace st
