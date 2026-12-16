#include "LibraryView.h"
#include "MacSources.h"
#include "Benchmark.h"
#include "Performance.h"
#include "WorkstationMenu.h"
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#include <cerrno>
#ifdef SOUNDPLUS_CANDIDATE_SHA
// Embedded in the linked Mach-O so the evidence tool can identify a stale executable.
[[gnu::used]] static const char candidateSource[] = "SOUNDPLUS-CANDIDATE:" SOUNDPLUS_CANDIDATE_SHA;
#endif
class SoundPlusApplication final : public juce::JUCEApplication
{
  public:
    const juce::String getApplicationName() override
    {
        return "SoundPlus";
    }
    const juce::String getApplicationVersion() override
    {
        return JUCE_APPLICATION_VERSION_STRING;
    }
    bool moreThanOneInstanceAllowed() override
    {
        return true;
    }
    void initialise(const juce::String &) override
    {
        auto args = getCommandLineParameterArray();
        auto planAt = args.indexOf("--benchmark-plan");
        if (planAt >= 0 && planAt + 1 < args.size())
        {
            auto p = juce::JSON::parse(juce::File(args[planAt + 1]));
            sp::performance.delayedRoot = p["delayedRoot"].toString();
            sp::performance.delayMs = (int)p["delayMs"];
            sp::performance.expectedFiles = (juce::int64)p["expectedFiles"];
        }
        auto dir = juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
                       .getChildFile("Application Support")
                       .getChildFile("SoundPlus");
        auto at = args.indexOf("--data-dir");
        if (at >= 0 && at + 1 < args.size())
            dir = juce::File(args[at + 1]);
        instanceLock = std::make_unique<juce::InterProcessLock>(
            "SoundPlus-" + juce::String(dir.getFullPathName().hashCode64()));
        // The name-hash lock above differs for path aliases (/tmp vs /private/tmp, letter case, "..").
        // A flock on a file inside the catalog folder is resolved by the kernel per inode, so every
        // spelling of one folder contends for the same lock. Volumes without flock keep the name lock.
        bool catalogLocked = false;
        if (dir.createDirectory())
        {
            catalogLockFd = ::open(dir.getChildFile("library.lock").getFullPathName().toRawUTF8(),
                                   O_RDWR | O_CREAT | O_CLOEXEC, 0644);
            if (catalogLockFd >= 0 && ::flock(catalogLockFd, LOCK_EX | LOCK_NB) != 0)
                catalogLocked = errno == EWOULDBLOCK;
        }
        if (catalogLocked || !instanceLock->enter(0))
        {
            // Bring the window that owns this catalog forward and say which catalog it is.
            if (auto owner = dir.getChildFile("owner.json"); owner.existsAsFile())
                if (auto pid = (int)juce::JSON::parse(owner)["pid"]; pid > 0)
                    sp::activateProcess(pid);
            juce::AlertWindow::showMessageBoxAsync(
                juce::MessageBoxIconType::WarningIcon, "SoundPlus is already open",
                "The catalog in \"" + dir.getFullPathName() +
                    "\" is in use by another SoundPlus window, which has been brought to the front.",
                "OK", nullptr, juce::ModalCallbackFunction::create([](int) { juce::JUCEApplication::quit(); }));
            return;
        }
        {
            auto *owner = new juce::DynamicObject();
            owner->setProperty("pid", (int)::getpid());
            dir.getChildFile("owner.json").replaceWithText(juce::JSON::toString(juce::var(owner)));
        }
        applyPendingCatalogRestore(dir);
        bool enableAI = !args.contains("--disable-ai");
        if (planAt >= 0 && planAt + 1 < args.size())
            enableAI =
                juce::JSON::parse(juce::File(args[planAt + 1]))["mode"].toString().startsWith("semantic");
        juce::File modelDirectory;
        auto modelAt = args.indexOf("--model-dir");
        if (modelAt >= 0 && modelAt + 1 < args.size())
            modelDirectory = juce::File(args[modelAt + 1]);
        window = std::make_unique<Window>(dir.getChildFile("library.sqlite"), enableAI, modelDirectory,
                                          planAt >= 0);
        sp::activateDesktopApplication();
        menus = std::make_unique<WorkstationMenu>(*window->workstation);
#if JUCE_MAC
        juce::MenuBarModel::setMacMainMenu(menus.get());
#else
        window->setMenuBar(menus.get());
#endif
        window->toFront(true);
        for (int i = 0; i + 1 < args.size(); ++i)
            if (args[i] == "--add-folder")
                window->view->addFolder(juce::File(args[++i]));
        auto outputAt = args.indexOf("--benchmark-output");
        if (planAt >= 0 && outputAt >= 0)
        {
            auto plan = juce::JSON::parse(juce::File(args[planAt + 1]));
            if (plan["mode"].toString().startsWith("semantic-designer") ||
                (plan["mode"].toString() == "native-effects" ||
                 plan["mode"].toString() == "advanced-effects"))
            {
                window->workstation->showDesigner(true);
                window->workstation->designer.session.open(juce::File(plan["designFile"].toString()));
            }
            benchmark = std::make_unique<sp::Benchmark>(*window->view, juce::File(args[planAt + 1]),
                                                        juce::File(args[outputAt + 1]),
                                                        &window->workstation->designer);
        }
    }
    static void applyPendingCatalogRestore(const juce::File &dir)
    {
        // Scheduled from "Restore catalog backup…"; runs before any catalog connection opens.
        auto marker = dir.getChildFile("restore-pending.json");
        if (!marker.existsAsFile())
            return;
        auto name = juce::JSON::parse(marker)["backup"].toString();
        marker.deleteFile();
        auto catalog = dir.getChildFile("library.sqlite");
        auto backup = dir.getChildFile(name);
        juce::String error;
        if (name.isEmpty() || name.containsAnyOf("/\\") || backup.getParentDirectory() != dir ||
            !sp::restoreCatalogBackup(catalog, backup, error))
            juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon,
                                                   "Catalog restore failed",
                                                   (error.isEmpty() ? juce::String("Invalid backup request") : error) +
                                                       ". The current catalog was kept.");
        else
            juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::InfoIcon, "Catalog restored",
                                                   "Restored " + name + ". The previous catalog was kept beside it.");
    }
    void shutdown() override
    {
        benchmark.reset();
        if (menus)
        {
#if JUCE_MAC
            juce::MenuBarModel::setMacMainMenu(nullptr);
#else
            window->setMenuBar(nullptr);
#endif
            menus.reset();
        }
        window.reset();
        if (instanceLock)
            instanceLock->exit();
        instanceLock.reset();
        if (catalogLockFd >= 0)
            ::close(catalogLockFd); // Releases the flock.
        catalogLockFd = -1;
    }
    void systemRequestedQuit() override
    {
        if (window)
        {
            window->workstation->designer.commitNames();
            window->workstation->designer.session.closeWhenSafe([this] { quit(); });
        }
        else
            quit();
    }
    void anotherInstanceStarted(const juce::String &) override {}

  private:
    struct Window : juce::DocumentWindow
    {
        sp::LibraryView *view = nullptr;
        Workstation *workstation = nullptr;
        explicit Window(const juce::File &db, bool enableAI, const juce::File &modelDirectory, bool benchmark)
            : DocumentWindow("SoundPlus", juce::Colour(0xff101419), DocumentWindow::allButtons)
        {
            setUsingNativeTitleBar(true);
            workstation = new Workstation(db, enableAI, modelDirectory, benchmark);
            view = &workstation->library;
            setContentOwned(workstation, true);
            setResizable(true, true);
            setResizeLimits(sp::ui::workspace::minimumWindowWidth, sp::ui::workspace::minimumWindowHeight,
                            3200, 2200);
            centreWithSize(1360, 860);
            if (!benchmark)
                restoreWindowStateFromString(workstation->preferences.getValue("window"));
            setVisible(true);
            toFront(true);
        }
        ~Window() override
        {
            if (workstation)
                workstation->preferences.setValue("window", getWindowStateAsString());
        }
        void closeButtonPressed() override
        {
            juce::JUCEApplication::getInstance()->systemRequestedQuit();
        }
    };
    std::unique_ptr<Window> window;
    std::unique_ptr<WorkstationMenu> menus;
    std::unique_ptr<sp::Benchmark> benchmark;
    std::unique_ptr<juce::InterProcessLock> instanceLock;
    int catalogLockFd = -1;
};
START_JUCE_APPLICATION(SoundPlusApplication)
