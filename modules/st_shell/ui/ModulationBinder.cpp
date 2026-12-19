namespace st
{

ModulationBinder::ModulationBinder (mod::ModMatrix& m, juce::Component& r, ModulationPanel* p)
    : matrix (m), root (&r)
{
    attachPanel (p);
    refresh();
    startTimerHz (2);
}

ModulationBinder::~ModulationBinder()
{
    stopTimer();
    *alive = false;

    if (panel != nullptr)
        panel->onSourceDrag = nullptr;
    if (strip != nullptr)
        strip->onSourceDrag = nullptr;

    for (auto& b : bindings)
        unbind (b);
    for (auto& z : zoneBindings)
        if (z.component != nullptr)
        {
            z.zones->setModulationZoneBinding (z.zone, {});
            z.zones->setModulationZoneHint (z.zone, false, {});
        }
}

void ModulationBinder::attachPanel (ModulationPanel* p)
{
    if (panel != nullptr)
        panel->onSourceDrag = nullptr;

    panel = p;

    if (p != nullptr)
        p->onSourceDrag = [this] (int i) { setDragSource (i); };
}

void ModulationBinder::attachStrip (ModulationStrip* s)
{
    if (strip != nullptr)
        strip->onSourceDrag = nullptr;

    strip = s;

    if (s != nullptr)
        s->onSourceDrag = [this] (int i) { setDragSource (i); };
}

juce::Colour ModulationBinder::colourFor (int i) const
{
    const auto c = matrix.getSourceColour (i);
    return c.isTransparent() ? Theme::get().seriesColour (matrix.getSourceColourIndex (matrix.getSourceId (i))) : c;
}

void ModulationBinder::setAutoRefresh (bool b)
{
    autoRefresh = b;
}

void ModulationBinder::refresh()
{
    bindings.erase (std::remove_if (bindings.begin(), bindings.end(), [] (const Binding& b) { return b.knob == nullptr; }),
                    bindings.end());
    zoneBindings.erase (std::remove_if (zoneBindings.begin(), zoneBindings.end(), [] (const ZoneBinding& z) { return z.component == nullptr; }),
                        zoneBindings.end());

    if (root == nullptr)
        return;

    std::vector<juce::Component*> stack { root.getComponent() };
    while (! stack.empty())
    {
        auto* c = stack.back();
        stack.pop_back();

        if (dynamic_cast<ModulationPanel*> (c) != nullptr || dynamic_cast<ModulationStrip*> (c) != nullptr
            || dynamic_cast<ModulationPopover*> (c) != nullptr)
            continue;

        if (auto* knob = dynamic_cast<Knob*> (c))
        {
            const auto id = knob->getParameter().getParameterID();
            const bool known = std::any_of (bindings.begin(), bindings.end(), [knob] (const Binding& b) { return b.knob == knob; });
            if (! known && matrix.isTarget (id))
                bind (*knob, id);
        }

        if (auto* zones = dynamic_cast<ModulationZones*> (c))
            for (int i = 0; i < zones->getNumModulationZones(); ++i)
            {
                const bool known = std::any_of (zoneBindings.begin(), zoneBindings.end(),
                                                [c, i] (const ZoneBinding& z) { return z.component == c && z.zone == i; });
                auto* p = zones->getModulationZoneParameter (i);
                if (! known && p != nullptr && matrix.isTarget (p->getParameterID()))
                    bindZone (*c, *zones, i, p->getParameterID());
            }

        for (auto* child : c->getChildren())
            stack.push_back (child);
    }
}

void ModulationBinder::bind (Knob& knob, const juce::String& id)
{
    Binding b;
    b.knob = &knob;
    b.paramId = id;
    b.previousMenu = knob.extendContextMenu;

    knob.setModulationSource ([m = &matrix, k = &knob, id] { return m->getDisplay (id, k->getNormalised()); });
    knob.onModulationDropped = [this, id] (int src) { createRouting (src, id); };
    knob.onModulationDepthBegin = [this] { matrix.beginUndoTransaction ("Modulation depth"); };
    knob.onModulationDepthDrag = [this, id] (float d) { changeDepth (id, d); };
    knob.onModulationDepthEnd = nullptr;
    knob.extendContextMenu = [this, prev = b.previousMenu, id] (juce::PopupMenu& menu)
    {
        if (prev) prev (menu);
        addMenuItems (menu, id);
    };

    if (dragSource >= 0)
        knob.setModulationDropHint (true, colourFor (dragSource));

    bindings.push_back (std::move (b));
}

void ModulationBinder::changeDepth (const juce::String& id, float d)
{
    for (auto& r : matrix.getRoutingsForTarget (id))
        matrix.setRoutingDepth (r.source, id, juce::jlimit (-1.0f, 1.0f, r.depth + d));
}

void ModulationBinder::bindZone (juce::Component& c, ModulationZones& zones, int zone, const juce::String& id)
{
    ModulationZones::Binding b;
    b.display = [m = &matrix, id] (float base) { return m->getDisplay (id, base); };
    b.dropped = [this, id] (int src) { createRouting (src, id); };
    b.depthBegin = [this] { matrix.beginUndoTransaction ("Modulation depth"); };
    b.depthDrag = [this, id] (float d) { changeDepth (id, d); };
    b.addMenuItems = [this, id] (juce::PopupMenu& menu) { addMenuItems (menu, id); };
    zones.setModulationZoneBinding (zone, std::move (b));
    if (dragSource >= 0) zones.setModulationZoneHint (zone, true, colourFor (dragSource));
    zoneBindings.push_back ({ &c, &zones, zone });
}

void ModulationBinder::unbind (Binding& b)
{
    if (auto* k = b.knob.getComponent())
    {
        k->setModulationSource ({});
        k->onModulationDropped = nullptr;
        k->onModulationDepthBegin = nullptr;
        k->onModulationDepthDrag = nullptr;
        k->extendContextMenu = b.previousMenu;
        k->setModulationDropHint (false);
    }
}

void ModulationBinder::createRouting (int sourceIndex, const juce::String& paramId)
{
    const auto src = matrix.getSourceId (sourceIndex);
    if (! matrix.isValidSource (src))
        return;

    const bool existed = matrix.getRouting (src, paramId).has_value();
    if (! existed && matrix.addRouting (src, paramId, defaultDepth) && onRoutingCreated)
        onRoutingCreated (src, paramId);

    if (panel != nullptr)
        panel->selectSource (sourceIndex);
    if (strip != nullptr)
        strip->selectSource (sourceIndex);

    setDragSource (-1);
}

void ModulationBinder::setDragSource (int i)
{
    dragSource = i;
    const auto c = i >= 0 ? colourFor (i) : juce::Colour();

    for (auto& b : bindings)
        if (auto* k = b.knob.getComponent())
            k->setModulationDropHint (i >= 0, c);
    for (auto& z : zoneBindings)
        if (z.component != nullptr)
            z.zones->setModulationZoneHint (z.zone, i >= 0, c);
}

void ModulationBinder::addMenuItems (juce::PopupMenu& menu, const juce::String& paramId)
{
    const auto routings = matrix.getRoutingsForTarget (paramId);
    auto* m = &matrix;
    std::weak_ptr<bool> weakAlive = alive;

    menu.addSeparator();
    menu.addSectionHeader ("Modulation");

    auto colourOf = [this] (mod::SourceId s) { return colourFor (matrix.getSourceIndex (s)); };

    for (auto& r : routings)
    {
        const auto label = "Remove " + modulation_detail::displayName (matrix.getSourceName (r.source)) + "  ("
                         + params::formatPercent (r.depth * 100.0f, true) + (r.enabled ? ")" : ", off)");
        juce::PopupMenu::Item item (label);
        item.colour = colourOf (r.source);
        item.action = [m, s = r.source, paramId] { m->removeRouting (s, paramId); };
        menu.addItem (std::move (item));
    }

    if (routings.size() > 1)
        menu.addItem ("Remove all modulation", [m, paramId] { m->removeAllRoutingsForTarget (paramId); });

    juce::PopupMenu add;
    const bool full = matrix.getNumRoutings() >= matrix.getConfig().maxRoutings;
    for (int i = 0; i < matrix.getNumSources(); ++i)
    {
        const auto s = matrix.getSourceId (i);
        const bool routed = std::any_of (routings.begin(), routings.end(), [s] (const mod::Routing& r) { return r.source == s; });

        juce::PopupMenu::Item item (modulation_detail::displayName (matrix.getSourceName (s)));
        item.colour = colourOf (s);
        item.isTicked = routed;
        item.isEnabled = ! routed && ! full;
        item.action = [weakAlive, this, i, paramId]
        {
            if (auto a = weakAlive.lock(); a != nullptr && *a)
                createRouting (i, paramId);
        };
        add.addItem (std::move (item));
    }

    menu.addSubMenu (full ? "Modulate with (all slots used)" : "Modulate with", add, ! full || ! routings.empty());
}

void ModulationBinder::timerCallback()
{
    if (autoRefresh)
        refresh();

    // Safety net: clear drop hints if a drag ended without the panel noticing.
    if (dragSource >= 0 && root != nullptr)
    {
        auto* container = dynamic_cast<juce::DragAndDropContainer*> (root.getComponent());
        if (container == nullptr)
            container = juce::DragAndDropContainer::findParentDragContainerFor (root.getComponent());
        if (container != nullptr && ! container->isDragAndDropActive())
            setDragSource (-1);
    }
}

} // namespace st
