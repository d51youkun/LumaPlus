#include "CTRPluginFrameworkImpl/System/Scheduler.hpp"
#include "CTRPluginFramework/System/System.hpp"
#include "CTRPluginFramework/System/Lock.hpp"
#include "CTRPluginFramework/Graphics/OSD.hpp"
#include "CTRPluginFramework/Utils/Utils.hpp"
#include "CTRPluginFrameworkImpl/System/SystemImpl.hpp"
#include "CTRPluginFrameworkImpl/Config.hpp"

namespace CTRPluginFramework
{
#define SCH_DEBUG 0

    // Can be redefined for bigger stack sizes
    u32 __attribute__((weak)) GetTaskWorkerStackSize(u32 workerID) {
    #if CTRPF_SCHEDULER_APPCORE_ONLY
        // Workers 2 and 3 are not started
        return workerID < 2 ? CTRPF_SCHEDULER_STACK_SIZE : 0;
    #else
        return CTRPF_SCHEDULER_STACK_SIZE;
    #endif
    }

    Scheduler   Scheduler::_singleton;
    void Scheduler__CoreHandler(void *arg);

    Scheduler::Core::Core(u32 index) :
        thread(Scheduler__CoreHandler, GetTaskWorkerStackSize(index), 1 , 1)
    {
        LightEvent_Init(&newTaskEvent, RESET_STICKY);
    }

    void    Scheduler::Core::Assign(const Task &task)
    {
        if (state != Core::Idle)
            return;

        state = Core::Busy;
        taskCtx = task.context;
        taskCtx->flags = Task::Scheduled;
        LightEvent_Signal(&newTaskEvent);
    }

    void     Scheduler__CoreHandler(void *arg)
    {
        Scheduler::Core &core = *reinterpret_cast<Scheduler::Core *>(arg);

        core.tlsPtr = getThreadLocalStorage();

        while (core.state != Scheduler::Core::Exit)
        {
            // Reset core state
            core.state = Scheduler::Core::Idle;

            // Fetch a task from the queue
            Scheduler::_PollTask(core);

            if (core.taskCtx == nullptr)
            {
                LightEvent_Wait(&core.newTaskEvent);
                LightEvent_Clear(&core.newTaskEvent);
            }

            if (SystemImpl::Status())
            {
                // During shut down, a task assigned to this core won't run, release whoever waits for it
                if (core.taskCtx != nullptr && core.taskCtx.use_count() > 1)
                {
                    core.taskCtx->result = -1;
                    core.taskCtx->flags = Task::Finished;
                    LightEvent_Signal(&core.taskCtx->event);
                }
                core.taskCtx.reset();
                return;
            }
#if SCH_DEBUG
            OSD::Notify(Utils::Format("New task on core: %d", core.id));
#endif
            core.state = Scheduler::Core::Busy;

            auto&       taskCtx = core.taskCtx;
            TaskContext *ctx = taskCtx.get();

            if (ctx != nullptr && ctx->func != nullptr)
            {
                ctx->flags = Task::Processing;

                ctx->result = ctx->func(ctx->arg);
            }

            // Signal the task is done if the TaskContext isn't detached
            if (taskCtx.use_count() > 1)
            {
                ctx->flags = Task::Finished;
                LightEvent_Signal(&ctx->event);
            }

            // Release Core::taskContext ownership
            taskCtx.reset();
#if SCH_DEBUG
            OSD::Notify(Utils::Format("Task ended on core: %d", core.id));
#endif
        }
    }

    int     Scheduler::Schedule(const Task& task)
    {
        Lock    lock(_singleton._mutex);
        auto&    cores = _singleton._cores;

        if (task.context == nullptr)
            return -1;

        TaskContext *ctx = task.context.get();

    #if CTRPF_SCHEDULER_APPCORE_ONLY
        // Every worker is on the application core
        ctx->affinity = AppCore;
    #else
        if (SystemImpl::IsNew3DS && ctx->affinity > AllCores)
            ctx->affinity = AllCores;

        if (!SystemImpl::IsNew3DS && ctx->affinity > OldCores)
            ctx->affinity = OldCores;

        if (ctx->affinity == -1)
            ctx->affinity = AllCores;
    #endif

        // Ensure memory is updated
        if (!SystemImpl::IsCitra) svcFlushProcessDataCache(Process::GetHandle(), (u32)ctx, sizeof(TaskContext));
        if (ctx->arg)
            if (!SystemImpl::IsCitra) svcFlushProcessDataCache(Process::GetHandle(), (u32)ctx->arg, 0x1000);

        // Search for an idle core matching the Task affinity
        // NewAppCore -> AppCore (0x21) -> AppCore (0x20) -> SysCore
        for (s32 i = 3; i >= 0; --i)
        {
            if (cores[i]->state == Core::Idle && cores[i]->id & ctx->affinity)
            {
                cores[i]->Assign(task);
                return 0;
            }
        }

        // Enqueue the task
        ctx->flags = Task::Scheduled;
        _singleton._tasks.push_back(task.context);

        return 0;
    }

    void    Scheduler::Initialize(void)
    {
        auto& _cores = _singleton._cores;

    #if CTRPF_SCHEDULER_APPCORE_ONLY
        // Two handlers on Core0
        for (int i = 0; i < 2; ++i)
        {
            _cores[i] = std::make_unique<Core>(i);
            _cores[i]->id = AppCore;
            _cores[i]->thread.affinity = 0;
            _cores[i]->thread.priority = CTRPF_SCHEDULER_APPCORE_PRIORITY;
            _cores[i]->thread.Start(_cores[i].get());
        }

        // The others are not started
        for (int i = 2; i < 4; ++i)
        {
            _cores[i] = std::make_unique<Core>(i);
            _cores[i]->state = Core::Exit;
        }
    #else
        // Create handler on Core0
        _cores[1] = std::make_unique<Core>(1);
        _cores[1]->id = AppCore;
        _cores[1]->thread.affinity = 0;
        _cores[1]->thread.priority = 0x20;
        _cores[1]->thread.Start(_cores[1].get());

        // Create another handler on Core0
        _cores[2] = std::make_unique<Core>(2);
        _cores[2]->id = AppCore;
        _cores[2]->thread.affinity = 0;
        _cores[2]->thread.priority = 0x21;
        _cores[2]->thread.Start(_cores[2].get());

        // Create handler on Core1
        _cores[0] = std::make_unique<Core>(0);
        _cores[0]->id = SysCore;
        _cores[0]->thread.affinity = 1;
        _cores[0]->thread.priority = 0x20;
        _cores[0]->thread.Start(_cores[0].get());

        // Create handler on Core2 (N3DS only)
        _cores[3] = std::make_unique<Core>(3);
        if (!System::IsNew3DS())
        {
            _cores[3]->state = Core::Exit;
        }
        else
        {
            _cores[3]->id = NewAppCore;
            _cores[3]->thread.affinity = 2;
            _cores[3]->thread.priority = 0x18;
            _cores[3]->thread.Start(_cores[3].get());
        }
    #endif
    }

    void    Scheduler::Exit(void)
    {
        {
            Lock lock(_singleton._mutex);

            for (auto& core : _singleton._cores)
            {
                core->state = Core::Exit;
                LightEvent_Signal(&core->newTaskEvent);
            }
        }

        // Wait for the workers to finish their task and return, so that none runs while the process exits.
        // This is bounded, the plugin loader only waits so long for the plugin's reply
        for (auto& core : _singleton._cores)
            if (core->thread.GetStatus() == ThreadEx::RUNNING)
                core->thread.JoinTimeout(false, 2000000000ULL);
    }

    bool    Scheduler::CurrentThreadIsTaskHandler(void)
    {
        void *current = getThreadLocalStorage();

        for (const auto& core : _singleton._cores)
            if (core->tlsPtr == current)
                return true;

        return false;
    }

    // Function only called from a Scheduler::Core obj
    void    Scheduler::_PollTask(Core& core)
    {
        Lock    lock(_singleton._mutex);
        auto&   tasks = _singleton._tasks;

        // Check current core flags after lock is acquired
        if (core.state == Core::Busy)
            return; ///< We were assigned a task by the Scheduler

        // If there are tasks in the queue
        for (auto& task : tasks)
        {
            // If the task's affinity match this core
            if (task->affinity & core.id)
            {
                core.taskCtx = task;
                tasks.erase(std::remove(tasks.begin(), tasks.end(), task), tasks.end());
                return;
            }
        }
    }
}
