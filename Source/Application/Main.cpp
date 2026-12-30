#include "../UI/MainComponent.h"

namespace
{
class MainWindow final : public juce::DocumentWindow
{
public:
    explicit MainWindow (son::Session& s)
        : juce::DocumentWindow ("Son", son::Theme::get().background, juce::DocumentWindow::allButtons), session (s)
    {
        setUsingNativeTitleBar (false);
        setTitleBarHeight (28);
        auto* main = new son::MainComponent (session);
        main->onTitleChanged = [this] { setName (session.title() + " - Son"); };
        main->onQuit = [] { juce::JUCEApplication::getInstance()->systemRequestedQuit(); };
        setContentOwned (main, true);
        setResizable (true, false);
        setResizeLimits (1160, 640, 10000, 10000);
        main->onTitleChanged();
        const auto saved = session.settings->getValue ("window");
        if (saved.isEmpty() || ! restoreWindowStateFromString (saved))
        {
            const auto area = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay()->userBounds.toNearestInt();
            centreWithSize (std::min (getWidth(), area.getWidth() - 40), std::min (getHeight(), area.getHeight() - 40));
        }
        setVisible (true);
        main->grabKeyboardFocus();
    }
    ~MainWindow() override { session.settings->setValue ("window", getWindowStateAsString()); }
    void closeButtonPressed() override { juce::JUCEApplication::getInstance()->systemRequestedQuit(); }
    [[nodiscard]] son::MainComponent& main() { return *dynamic_cast<son::MainComponent*> (getContentComponent()); }

private:
    son::Session& session;
};

class SonApplication final : public juce::JUCEApplication
{
public:
    const juce::String getApplicationName() override { return "Son"; }
    const juce::String getApplicationVersion() override { return JUCE_APPLICATION_VERSION_STRING; }
    bool moreThanOneInstanceAllowed() override { return true; }

    void initialise (const juce::String& commandLine) override
    {
        son::Session::Options options;
        options.settingsFile = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                                  #if JUCE_MAC
                                   .getChildFile ("Application Support")
                                  #endif
                                   .getChildFile ("Son/settings.xml");
        session = std::make_unique<son::Session> (options);
        son::Theme::select (session->settings->getIntValue ("theme", 0));
        look = std::make_unique<son::Look>();
        juce::LookAndFeel::setDefaultLookAndFeel (look.get());
        juce::Desktop::getInstance().setGlobalScaleFactor (static_cast<float> (juce::jlimit (50, 300, session->settings->getIntValue ("uiScale", 100))) / 100.0f);
        window = std::make_unique<MainWindow> (*session);
        const auto path = commandLine.trim().unquoted();
        if (juce::File::isAbsolutePath (path))
            if (const auto r = session->open (juce::File (path)); r.failed()) session->setStatus (r.getErrorMessage());
        window->main().offerRecovery();
    }
    void shutdown() override
    {
        window.reset();
        session.reset();
        juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
        look.reset();
    }
    void systemRequestedQuit() override
    {
        if (window != nullptr) window->main().whenSafeToDiscard ([] { quit(); });
        else quit();
    }

private:
    std::unique_ptr<son::Session> session;
    std::unique_ptr<son::Look> look;
    std::unique_ptr<MainWindow> window;
};
}

START_JUCE_APPLICATION (SonApplication)
