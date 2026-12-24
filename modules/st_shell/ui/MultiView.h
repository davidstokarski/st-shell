#pragma once

namespace st
{

/** The multiview: every ST plug-in instance in the session, one row per track, each plug-in on the track a card of its own
    (Options::leftmostKind first, e.g. the EQ), all editable from here.

    - Cards come from ProcessorBase::createStripView() (an st::CardView). Instances of this plug-in embed their component
      directly; instances of other ST plug-ins (other binaries) are shown through a RemoteView: the owner
      renders the card off screen into pixels and gets the mouse events forwarded (shared registry api).
    - A track's cards share its width. Many of them on one track are shown small; "Small" shows every card small and more
      tracks at once. A click opens a card: it widens over the row, the others fold to narrow tabs until something else
      is clicked (or Esc). A closed card is a picture: only its power button works.
    - Rows are grouped by the host's track name (instances without one get a row each), with the track's name and colour. The
      outline of this instance's own card is brighter. Pins keep rows at the top; they are shared by every ST plug-in in the
      process (InstanceRegistry::setRowPinned), so pinning a track here pins it in every plug-in's multiview.
    - The track list on the right scrolls along with the rows. The bar on it lies over exactly the part of the list that is
      on screen and glides with every pixel scrolled; drag it, or click a name to go there.
    - The search looks at track names, plug-ins and what they say about themselves (ProcessorBase::getCard, e.g. styles).

    Meant to cover the whole editor (add it to the editor content at full size, delete it in onClose). */
class MultiView : public juce::Component, private InstanceRegistry::Listener
{
public:
    struct Options
    {
        juce::String leftmostKind = "ST EQ";
        /** Optional red glow (0..1) for the card of an instance of this plug-in (e.g. spectral collision with `own`). */
        std::function<float (ProcessorBase&)> glowFor;
        /** Only tracks with at least one plug-in of this kind are shown (empty = every track). The other ST
            plug-ins on those tracks are still shown next to it (ST DC: only the drum tracks). A pinned track
            without this kind is not shown (it stays pinned in the other plug-ins' multiviews). */
        juce::String requiredKind;
        /** Optional row order: rows are sorted by the lowest key of their instances of this plug-in (rows without
            one go last, in creation order). Pins still come first. E.g. ST DC sorts by drum part. */
        std::function<int (ProcessorBase&)> orderFor;
        /** Title in the multiview header (after the "ST" mark). */
        juce::String title = "Multiview";
    };

    explicit MultiView (ProcessorBase& own);
    MultiView (ProcessorBase& own, Options);
    ~MultiView() override;

    /** The user closed the multiview: delete it (asynchronously). */
    std::function<void()> onClose;

    int getNumRows() const noexcept { return (int) rows.size(); }
    int getNumModules() const noexcept { return (int) modules.size(); }
    /** Plug-ins of row `row`, left to right: kinds. */
    juce::StringArray getRowKinds (int row) const;
    /** The component showing instance `uid` (its own component, or the remote view proxy). */
    juce::Component* getModuleComponent (uint64_t uid) const;
    /** Opens the card of instance `uid` (0 = closes the open one), as a click on it does. At once without `animate`. */
    void openCard (uint64_t uid, bool animate = true);
    uint64_t getOpenCard() const noexcept { return open; }
    /** Row `row` is pinned (to the top). */
    bool isRowPinned (int row) const;
    /** Pins / unpins row `row` (as its pin button does: in every ST plug-in's multiview). */
    void setRowPinned (int row, bool shouldBePinned);
    /** Rebuilds the rows now (normally on registry changes). */
    void refresh() { rebuildRows(); }

    /** The search, as if typed. */
    void setSearch (const juce::String&);
    /** The row isn't hidden by the search. */
    bool isRowShown (int row) const;
    /** Every card small (true), or as large as there is room (false). */
    void setSmallCards (bool);
    /** Scrolling, in pixels. */
    float getScroll() const;
    float getMaxScroll() const;
    void setScroll (float);
    /** The part of the track list that is on screen, and how far the list itself is scrolled (pixels of the whole list). */
    juce::Range<float> getListBar() const;
    float getListScroll() const;
    juce::Component& getTrackList() const noexcept;
    /** One step of the animation (normally the display's clock). */
    void tick (double dt);

    void paint (juce::Graphics&) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress&) override;
    void mouseDown (const juce::MouseEvent&) override;

    class RemoteView;
    class Module;
    class Row;
    class Sidebar;
    class HeaderButton;
    class SizeSwitch;

private:
    struct View : juce::Viewport
    {
        std::function<void()> moved;
        void visibleAreaChanged (const juce::Rectangle<int>&) override { if (moved) moved(); }
    };

    ProcessorBase& own;
    Options options;
    std::vector<std::unique_ptr<Row>> rows;
    std::map<uint64_t, std::unique_ptr<Module>> modules;   // by instance uid (kept across rebuilds)
    View viewport;
    juce::Component holder;
    std::unique_ptr<Sidebar> sidebar;
    std::unique_ptr<SizeSwitch> sizes;
    std::unique_ptr<HeaderButton> menuButton, sidebarButton, closeButton, clearButton;
    juce::TextEditor search;
    juce::Rectangle<float> searchBox;
    juce::StringArray pinned;   // row keys: a copy of the shared pins (InstanceRegistry), refreshed by rebuildRows
    bool showSidebar = true, sortByName = false, smallCards = false, placing = false;
    float listHeight = 0.0f;
    int numShown = 0;
    double slow = 0.0;

    // a card opening or closing: every card's openness goes from where it is to its end while the row holds its place on screen
    uint64_t open = 0;
    struct Move { bool on = false; double time = 0.0; Row* row = nullptr; float from = 0.0f, to = 0.0f; } opening;
    struct Glide { bool on = false; double time = 0.0; float from = 0.0f, to = 0.0f; } glide;
    std::unique_ptr<FrameClock> clock;

    static constexpr int headerHeight = 48, sidebarWidth = 148;
    juce::String query() const { return search.getText().trim().toLowerCase(); }
    int namesWidth() const { return getWidth() < 760 ? 96 : 124; }
    void rebuildRows();
    void updateCards();
    void searchChanged();
    void place();
    void scrolled();
    float laneWidth() const;
    float listAt (float contentY) const;
    void scrollToRow (int index);
    void dragBarTo (float listY);
    void togglePin (const juce::String& key);
    void finishMoves();
    void showMenu();
    void instancesChanged() override { rebuildRows(); }
    void instanceRemoved (uint64_t uid, ProcessorBase*) override;
    void dropModule (uint64_t uid);
    friend class Row;
    friend class Sidebar;
    friend class Module;
};

} // namespace st
