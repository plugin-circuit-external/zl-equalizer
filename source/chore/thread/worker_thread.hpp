// Copyright (C) 2026 - zsliu98
// This file is part of ZLEqualizer
//
// ZLEqualizer is free software: you can redistribute it and/or modify it under the terms of the GNU Affero General Public License Version 3 as published by the Free Software Foundation.
//
// ZLEqualizer is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the GNU Affero General Public License for more details.
//
// You should have received a copy of the GNU Affero General Public License along with ZLEqualizer. If not, see <https://www.gnu.org/licenses/>.

#pragma once

#include <juce_events/juce_events.h>

namespace zlchore::thread {
    /**
     * a thread which calls runOnce() after each notify()
     * with ZLEQUALIZER_NO_THREADS, for platforms without threads, runOnce() is called from the message loop instead
     */
    class WorkerThread : public juce::Thread {
    public:
        explicit WorkerThread(const juce::String& name) : juce::Thread(name) {
        }

        /** should return early once threadShouldExit() */
        virtual void runOnce() = 0;

        void run() override {
            while (!threadShouldExit()) {
                const auto flag = wait(-1);
                juce::ignoreUnused(flag);
                if (threadShouldExit()) {
                    return;
                }
                runOnce();
            }
        }

#if ZLEQUALIZER_NO_THREADS
        bool startThread(juce::Thread::Priority) {
            is_running_ = true;
            return true;
        }

        bool stopThread(int) {
            is_running_ = false;
            updater_.cancelPendingUpdate();
            return true;
        }

        bool isThreadRunning() const { return is_running_; }

        void notify() {
            if (is_running_) {
                updater_.triggerAsyncUpdate();
            }
        }

    private:
        struct Updater final : juce::AsyncUpdater {
            explicit Updater(WorkerThread& worker) : worker_(worker) {
            }

            ~Updater() override { cancelPendingUpdate(); }

            void handleAsyncUpdate() override { worker_.runOnce(); }

            WorkerThread& worker_;
        };

        Updater updater_{*this};
        bool is_running_{false};
#endif
    };
}
