#include "client.hpp"
#include "request.hpp"
#include "room.hpp"
#include "subscription.hpp"
#include "timeline.hpp"

#include <gdextension_interface.h>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/godot.hpp>

// The classes of the plugin come with the scene types, a game uses them like any node or object of Godot
namespace
{
    void initialize(godot::ModuleInitializationLevel level)
    {
        if (level != godot::MODULE_INITIALIZATION_LEVEL_SCENE)
        {
            return;
        }

        GDREGISTER_CLASS(AnsekaiRequest);
        GDREGISTER_CLASS(AnsekaiRoom);
        GDREGISTER_CLASS(AnsekaiSubscription);
        GDREGISTER_CLASS(AnsekaiTimeline);
        GDREGISTER_CLASS(AnsekaiClient);
    }

    void terminate(godot::ModuleInitializationLevel)
    {
    }
} // namespace

extern "C"
{
    GDExtensionBool GDE_EXPORT ansekai_library_init(GDExtensionInterfaceGetProcAddress get_proc_address, const GDExtensionClassLibraryPtr library,
                                                    GDExtensionInitialization *initialization)
    {
        godot::GDExtensionBinding::InitObject init(get_proc_address, library, initialization);

        init.register_initializer(initialize);
        init.register_terminator(terminate);
        init.set_minimum_library_initialization_level(godot::MODULE_INITIALIZATION_LEVEL_SCENE);

        return init.init();
    }
}
