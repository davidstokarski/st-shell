namespace st
{

UpdateNotice::UpdateNotice (const juce::String& product, const juce::String& newVersion, const juce::String& currentVersion)
    : Popover ("Update available"),
      headline (product + " " + newVersion + " is ready to download."),
      detail ("You have " + currentVersion + ". Do you want to update?")
{
    // the DAW keeps the keyboard (space bar): nobody asked for this window
    setWantsKeyboardFocus (false);
    setMouseClickGrabsKeyboardFocus (false);
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
    for (auto* b : { &update, &later })
    {
        b->setWantsKeyboardFocus (false);
        b->setMouseClickGrabsKeyboardFocus (false);
        addAndMakeVisible (b);
    }
    update.setToggleState (true, juce::dontSendNotification);
    update.onClick = [this] { accept(); };
    later.onClick = [this] { requestClose(); };
}

void UpdateNotice::accept()
{
    if (onUpdate) onUpdate();
    requestClose();
}

void UpdateNotice::mouseUp (const juce::MouseEvent& e)
{
    if (e.mouseWasClicked() && ! e.mods.isPopupMenu()) accept();
}

void UpdateNotice::layoutContent (juce::Rectangle<int> r)
{
    auto buttons = r.removeFromBottom (28);
    update.setBounds (buttons.removeFromRight (92));
    buttons.removeFromRight (8);
    later.setBounds (buttons.removeFromRight (76));
}

void UpdateNotice::paintContent (juce::Graphics& g)
{
    const auto& t = Theme::get();
    auto r = getContentBounds();
    g.setFont (fonts::medium (13.4f));
    g.setColour (t.text);
    g.drawText (headline, r.removeFromTop (18), juce::Justification::centredLeft, true);
    r.removeFromTop (2);
    g.setColour (t.textDim);
    g.drawText (detail, r.removeFromTop (18), juce::Justification::centredLeft, true);
}

//==============================================================================
UpdateOffer::UpdateOffer (ProcessorBase& p, juce::Component& c, int headerHeight) : proc (p), parent (c), top (headerHeight + gap)
{
    // Tests and render tools make their processor themselves: no website, no popup.
    if (proc.wrapperType != juce::AudioProcessor::wrapperType_Undefined) startTimer (700);
}

void UpdateOffer::timerCallback()
{
    if (! parent.isShowing()) return;
    if (! asked)
    {
        asked = true;
        if (! UpdateCheck::isEnabled()) { stopTimer(); return; }
        proc.updateCheck->refreshIfOld();
    }
    if (proc.updateCheck->isBusy()) return;

    stopTimer();   // once per opened window
    const auto version = proc.updateCheck->getVersionToOffer (JucePlugin_Name, ST_PRODUCT_VERSION);
    if (version.isEmpty()) return;
    proc.updateCheck->markOffered();
    show (version);
}

void UpdateOffer::show (const juce::String& newVersion)
{
    notice = std::make_unique<UpdateNotice> (JucePlugin_Name, newVersion, ST_PRODUCT_VERSION);
    notice->onUpdate = [] { juce::URL (UpdateCheck::kDownloadUrl).launchInDefaultBrowser(); };
    notice->onClose = [this] { visible.setTarget (0.0f); if (notice != nullptr) notice->setInterceptsMouseClicks (false, false); };
    notice->setBufferedToImage (true);   // displays move behind it
    notice->setAlwaysOnTop (true);
    parent.addAndMakeVisible (*notice);
    visible.snap (0.0f);
    visible.setTarget (1.0f);
    place();
    clock = std::make_unique<FrameClock> (parent, [this] (double dt) { animate (dt); });
}

void UpdateOffer::place()
{
    const auto size = UpdateNotice::getIdealSize();
    const float hidden = 1.0f - visible;
    notice->setAlpha (visible);
    notice->setBounds (parent.getWidth() - size.x + Popover::margin - gap, top - Popover::margin + juce::roundToInt (10.0f * hidden), size.x, size.y);
}

void UpdateOffer::animate (double dt)
{
    const bool moving = visible.tick (dt);
    place();
    if (moving) return;
    if (visible.target <= 0.0f) notice.reset();
    // done: stop the clock, but not from inside its own callback
    juce::MessageManager::callAsync ([safe = juce::WeakReference<UpdateOffer> (this)]
    {
        if (safe != nullptr && juce::exactlyEqual (safe->visible.current, safe->visible.target)) safe->clock.reset();
    });
}

} // namespace st
