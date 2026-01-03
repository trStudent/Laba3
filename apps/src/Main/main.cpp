/**
 * @file main.cpp
 * @brief Lab 3: Thread synchronization using Critical Sections and Events.
 * @author Timofei Romanchuck
 * @date 2026-01-03
 */

#include <iostream>
#include <vector>
#include <windows.h>
#include <algorithm>
#include <ctime>
#include <core/General/Thread.h> 

using namespace core::General;

/**
 * @struct MarkerContext
 * @brief Parameters passed to each Marker thread.
 */
struct MarkerContext {
    int id;                 /**< Ordinal identifier of the thread. */
    int* array;             /**< Pointer to the shared integer array. */
    int arraySize;          /**< Dimension of the shared array. */
    HANDLE hStartEvent;     /**< Signal to begin work (Manual Reset). */
    HANDLE hStuckEvent;     /**< Signal to Main that thread is stuck (Auto Reset). */
    HANDLE hResumeEvent;    /**< Signal from Main to continue work (Auto Reset). */
    HANDLE hTerminateEvent; /**< Signal from Main to exit (Auto Reset). */
    CRITICAL_SECTION* cs;   /**< Protects shared array and console output. */
};

/**
 * @brief Logic for the Marker thread.
 * Performs cyclic marking of random array elements until terminated.
 */
DWORD WINAPI MarkerRoutine(LPVOID lpParam) {
    MarkerContext* ctx = static_cast<MarkerContext*>(lpParam);
    
    // 1. Wait for the start signal from the main thread
    WaitForSingleObject(ctx->hStartEvent, INFINITE);

    // 2. Initialize RNG using the thread ID as a seed
    srand(static_cast<unsigned int>(ctx->id));
    int markedCount = 0;
    std::vector<int> markedIndices;

    // Wait handles for synchronization: [0] = Resume, [1] = Terminate
    HANDLE hWaitHandles[2] = { ctx->hResumeEvent, ctx->hTerminateEvent };

    // 3. Main working loop
    while (true) {
        int targetIndex = rand() % ctx->arraySize;

        EnterCriticalSection(ctx->cs);
        if (ctx->array[targetIndex] == 0) {
            // 3.3. Element is empty: mark it
            Sleep(5);
            ctx->array[targetIndex] = ctx->id;
            markedIndices.push_back(targetIndex);
            markedCount++;
            Sleep(5);
            LeaveCriticalSection(ctx->cs);
        }
        else {
            // 3.4. Element is occupied: thread is "stuck"
            std::cout << "\n[Marker " << ctx->id << "] Stuck at index: " << targetIndex 
                      << ", marked total: " << markedCount << std::endl;
            LeaveCriticalSection(ctx->cs);

            // 3.4.2. Signal Main that this thread cannot continue
            SetEvent(ctx->hStuckEvent);

            // 3.4.3. Wait for instructions from Main (Resume or Terminate)
            DWORD waitResult = WaitForMultipleObjects(2, hWaitHandles, FALSE, INFINITE);

            // 4. Check if Terminate signal was received
            if (waitResult == WAIT_OBJECT_0 + 1) {
                EnterCriticalSection(ctx->cs);
                // 4.1. Clean up: reset all elements marked by this thread to zero
                for (int idx : markedIndices) {
                    ctx->array[idx] = 0;
                }
                LeaveCriticalSection(ctx->cs);
                break; // Exit loop to finish the thread
            }
            // 5. If Resume signal was received (WAIT_OBJECT_0), continue the loop
        }
    }

    return 0;
}

int main() {
    // 1. Allocate shared memory
    int n;
    std::cout << "Enter array size: ";
    std::cin >> n;
    int* array = new int[n];

    // 2. Initialize array with zeros
    std::fill(array, array + n, 0);

    // 3. Input thread count
    int markerCount;
    std::cout << "Enter number of marker threads: ";
    std::cin >> markerCount;

    // Initialize synchronization primitives
    CRITICAL_SECTION cs;
    InitializeCriticalSection(&cs);

    // Start event is Manual Reset to wake all threads at once
    HANDLE hStartEvent = CreateEvent(NULL, TRUE, FALSE, NULL); 
    
    std::vector<MarkerContext*> contexts(markerCount);
    std::vector<Thread> threads;
    threads.reserve(markerCount);
    
    std::vector<HANDLE> hStuckEvents(markerCount);
    std::vector<bool> isAlive(markerCount, true);

    // 4. Launch Marker threads
    for (int i = 0; i < markerCount; i++) {
        contexts[i] = new MarkerContext();
        contexts[i]->id = i + 1;
        contexts[i]->array = array;
        contexts[i]->arraySize = n;
        contexts[i]->hStartEvent = hStartEvent;
        contexts[i]->hStuckEvent = CreateEvent(NULL, FALSE, FALSE, NULL);
        contexts[i]->hResumeEvent = CreateEvent(NULL, FALSE, FALSE, NULL);
        contexts[i]->hTerminateEvent = CreateEvent(NULL, FALSE, FALSE, NULL);
        contexts[i]->cs = &cs;

        hStuckEvents[i] = contexts[i]->hStuckEvent;

        // Use custom Thread wrapper for RAII management
        threads.push_back(Thread::create(NULL, 0, MarkerRoutine, contexts[i], 0, NULL));
    }

    // 5. Global signal to begin thread execution
    SetEvent(hStartEvent);

    int activeMarkers = markerCount;
    while (activeMarkers > 0) {
        // 6.1. Wait for all active markers to enter the "stuck" state
        std::vector<HANDLE> currentWaitHandles;
        for (int i = 0; i < markerCount; i++) {
            if (isAlive[i]) {
                currentWaitHandles.push_back(hStuckEvents[i]);
            }
        }

        WaitForMultipleObjects(static_cast<DWORD>(currentWaitHandles.size()), currentWaitHandles.data(), TRUE, INFINITE);

        // 6.2. Display current array state
        EnterCriticalSection(&cs);
        std::cout << "\nCurrent array state: ";
        for (int i = 0; i < n; i++) std::cout << array[i] << " ";
        std::cout << std::endl;
        LeaveCriticalSection(&cs);

        // 6.3. Request ID of the marker thread to terminate
        int killId;
        bool found = false;
        while (!found) {
            std::cout << "Enter marker ID to terminate (1-" << markerCount << "): ";
            std::cin >> killId;
            
            if (killId > 0 && killId <= markerCount && isAlive[killId - 1]) {
                found = true;
            } else {
                std::cout << "Invalid ID or marker already dead." << std::endl;
            }
        }

        // 6.4. Send termination signal to the chosen marker
        int idx = killId - 1;
        SetEvent(contexts[idx]->hTerminateEvent);

        // 6.5. Wait for the chosen thread to finish its cleanup and exit
        threads[idx].join(); 
        isAlive[idx] = false;
        activeMarkers--;

        // 6.6. Display array state after marker cleanup
        EnterCriticalSection(&cs);
        std::cout << "Array state after termination: ";
        for (int i = 0; i < n; i++) std::cout << array[i] << " ";
        std::cout << std::endl;
        LeaveCriticalSection(&cs);

        // 6.7. Signal remaining threads to continue working
        for (int i = 0; i < markerCount; i++) {
            if (isAlive[i]) {
                SetEvent(contexts[i]->hResumeEvent);
            }
        }
    }

    // Final resource cleanup
    std::cout << "All threads finished. Cleaning up resources..." << std::endl;
    for (int i = 0; i < markerCount; i++) {
        CloseHandle(contexts[i]->hStuckEvent);
        CloseHandle(contexts[i]->hResumeEvent);
        CloseHandle(contexts[i]->hTerminateEvent);
        delete contexts[i];
    }
    CloseHandle(hStartEvent);
    DeleteCriticalSection(&cs);
    delete[] array;

    return 0;
}