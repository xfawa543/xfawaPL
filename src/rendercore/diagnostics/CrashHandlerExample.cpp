// CrashHandlerExample.cpp — Example of using the crash protection system
// Demonstrates crash handler initialization, callbacks, and report generation

#include "CrashHandler.h"
#include "Diagnostics.h"
#include <cstdio>
#include <csignal>
#include <cstdlib>

using namespace xraphics::diagnostics;

// Example 1: Basic crash handler initialization
void ExampleBasicInitialization() {
    printf("\n=== Example 1: Basic Crash Handler Initialization ===\n");
    
    // Initialize crash handler with default configuration
    CrashHandlerConfig config;
    config.enableExceptionHandling = true;
    config.enableSignalHandling = true;
    config.enableWindowsExceptionFilter = true;
    config.generateCrashReport = true;
    config.captureStackTrace = true;
    
    if (CrashProtection::Initialize(config)) {
        printf("Crash handler initialized successfully\n");
    } else {
        printf("Failed to initialize crash handler\n");
        return;
    }
    
    // Install crash handlers
    if (CrashProtection::Install()) {
        printf("Crash handlers installed successfully\n");
    } else {
        printf("Failed to install crash handlers\n");
    }
    
    printf("Basic crash handler initialization example completed\n");
}

// Example 2: Crash callback
void ExampleCrashCallback() {
    printf("\n=== Example 2: Crash Callback ===\n");
    
    // Register a crash callback
    CrashProtection::OnCrash([](const CrashDetails& details) {
        printf("\n!!! CRASH DETECTED !!!\n");
        printf("Crash Type: %s\n", CrashTypeToString(details.crashType));
        printf("Exception/Signal: %s\n", details.exceptionName.c_str());
        printf("Exception Code: %d\n", details.exceptionCode);
        printf("Fault Address: 0x%lx\n", details.faultAddress);
        printf("Thread ID: %d\n", details.threadId);
        printf("Description: %s\n", details.crashDescription.c_str());
        
        if (!details.stackTrace.empty()) {
            printf("\nStack Trace:\n%s\n", details.stackTrace.c_str());
        }
    });
    
    printf("Crash callback registered\n");
    printf("Crash callback example completed\n");
}

// Example 3: Manual crash report generation (for testing)
void ExampleManualCrashReport() {
    printf("\n=== Example 3: Manual Crash Report Generation ===\n");
    
    // Manually trigger a crash report (for testing purposes)
    CrashHandler& handler = CrashHandler::GetInstance();
    
    bool success = handler.TriggerCrashReport(
        CrashType::ACCESS_VIOLATION,
        0xC0000005,  // ACCESS_VIOLATION on Windows
        "Simulated access violation for testing"
    );
    
    if (success) {
        printf("Manual crash report generated successfully\n");
        printf("Check crash_report.txt for details\n");
    } else {
        printf("Failed to generate manual crash report\n");
    }
    
    printf("Manual crash report example completed\n");
}

// Example 4: RAII crash handler
void ExampleRAIIHandler() {
    printf("\n=== Example 4: RAII Crash Handler ===\n");
    
    {
        // Automatically install crash handler
        ScopedCrashHandler scopedHandler;
        
        printf("Scoped crash handler installed\n");
        printf("Crash handler will be automatically uninstalled when scope exits\n");
        
        // Simulate some work
        Diagnostics::GetInstance().LogSystemInfo("Working with crash protection enabled");
        
    } // Crash handler automatically uninstalled here
    
    printf("Scoped crash handler uninstalled\n");
    printf("RAII crash handler example completed\n");
}

// Example 5: Custom crash handler configuration
void ExampleCustomConfiguration() {
    printf("\n=== Example 5: Custom Crash Handler Configuration ===\n");
    
    CrashHandlerConfig config;
    
    // Enable exception handling
    config.enableExceptionHandling = true;
    config.enableSignalHandling = true;
    config.enableWindowsExceptionFilter = true;
    
    // Enable crash report generation
    config.generateCrashReport = true;
    config.reportDirectory = ".";
    
    // Enable stack trace capture
    config.captureStackTrace = true;
    config.maxStackTraceFrames = 32;
    
    // Enable log preservation
    config.preserveRecentLogs = true;
    config.preservedLogEvents = 50;
    
    // Safety settings
    config.asyncSignalSafe = true;
    
    if (CrashProtection::Initialize(config)) {
        printf("Custom crash handler configuration applied\n");
    }
    
    // Set minimum log level to preserve
    CrashHandler::GetInstance().SetPreserveLogLevel(LogLevel::INFO);
    
    printf("Custom configuration example completed\n");
}

// Example 6: Simulated crash scenarios
void ExampleSimulatedCrashes() {
    printf("\n=== Example 6: Simulated Crash Scenarios ===\n");
    
    // Initialize crash handler
    CrashProtection::Initialize();
    CrashProtection::Install();
    
    // Register callback
    CrashProtection::OnCrash([](const CrashDetails& details) {
        printf("\nSimulated crash detected:\n");
        printf("  Type: %s\n", CrashTypeToString(details.crashType));
        printf("  Description: %s\n", details.crashDescription.c_str());
    });
    
    // Simulate different crash types
    printf("\n1. Simulating access violation...\n");
    CrashHandler::GetInstance().TriggerCrashReport(
        CrashType::ACCESS_VIOLATION,
        0xC0000005,
        "Simulated access violation"
    );
    
    printf("\n2. Simulating stack overflow...\n");
    CrashHandler::GetInstance().TriggerCrashReport(
        CrashType::STACK_OVERFLOW,
        0xC00000FD,
        "Simulated stack overflow"
    );
    
    printf("\n3. Simulating illegal instruction...\n");
    CrashHandler::GetInstance().TriggerCrashReport(
        CrashType::ILLEGAL_INSTRUCTION,
        0xC000001D,
        "Simulated illegal instruction"
    );
    
    printf("\nSimulated crashes example completed\n");
}

// Example 7: Crash protection in a render loop
void ExampleCrashProtectionInRenderLoop() {
    printf("\n=== Example 7: Crash Protection in Render Loop ===\n");
    
    // Initialize crash protection
    CrashHandlerConfig config;
    config.generateCrashReport = true;
    config.preserveRecentLogs = true;
    
    CrashProtection::Initialize(config);
    CrashProtection::Install();
    
    // Register crash callback
    CrashProtection::OnCrash([](const CrashDetails& details) {
        printf("\nRender loop crash detected!\n");
        printf("This crash occurred during rendering.\n");
        printf("Crash report has been saved.\n");
    });
    
    // Simulate render loop
    printf("Starting simulated render loop with crash protection...\n");
    
    for (int frame = 0; frame < 10; ++frame) {
        // Simulate rendering work
        Diagnostics::GetInstance().LogWithFrame(
            LogLevel::DEBUG, 
            LogCategory::RENDER, 
            frame, 
            "Rendering frame"
        );
        
        // Simulate occasional error
        if (frame == 5) {
            Diagnostics::GetInstance().LogWarning(
                "Warning: Frame " + std::to_string(frame) + " took longer than expected"
            );
        }
        
        // Simulate a small delay
        // std::this_thread::sleep_for(std::chrono::milliseconds(16));
    }
    
    printf("Render loop completed successfully\n");
    printf("Crash protection in render loop example completed\n");
}

// Example 8: Checking crash details
void ExampleCheckCrashDetails() {
    printf("\n=== Example 8: Checking Crash Details ===\n");
    
    // Initialize and trigger a simulated crash
    CrashProtection::Initialize();
    CrashProtection::Install();
    
    CrashHandler::GetInstance().TriggerCrashReport(
        CrashType::EXCEPTION,
        0,
        "Test exception"
    );
    
    // Check if crash was detected
    if (CrashProtection::GetDetails().hasCrash) {
        CrashDetails details = CrashProtection::GetDetails();
        
        printf("Crash details:\n");
        printf("  Has Crash: %s\n", details.hasCrash ? "Yes" : "No");
        printf("  Crash Type: %s\n", CrashTypeToString(details.crashType));
        printf("  Exception Name: %s\n", details.exceptionName.c_str());
        printf("  Exception Code: 0x%X\n", details.exceptionCode);
        printf("  Fault Address: 0x%lx\n", details.faultAddress);
        printf("  Thread ID: %d\n", details.threadId);
        printf("  Timestamp: %llu ms\n", details.timestamp);
        printf("  Description: %s\n", details.crashDescription.c_str());
    } else {
        printf("No crash detected\n");
    }
    
    printf("Check crash details example completed\n");
}

// Example 9: Preserving logs before crash
void ExamplePreserveLogs() {
    printf("\n=== Example 9: Preserving Logs Before Crash ===\n");
    
    // Initialize crash handler with log preservation
    CrashHandlerConfig config;
    config.preserveRecentLogs = true;
    config.preservedLogEvents = 100;
    
    CrashHandler& handler = CrashHandler::GetInstance();
    handler.Initialize(config);
    
    // Set minimum log level to preserve
    handler.SetPreserveLogLevel(LogLevel::INFO);
    
    // Log some events
    Diagnostics::GetInstance().LogSystemInfo("Event 1");
    Diagnostics::GetInstance().LogSystemInfo("Event 2");
    Diagnostics::GetInstance().LogWarning("Warning event");
    Diagnostics::GetInstance().LogError(XR_INTERNAL_ERROR, "Error event");
    
    // Preserve logs
    handler.PreserveRecentLogs();
    
    // Check preserved logs
    std::vector<DiagnosticEvent> preservedLogs = handler.GetPreservedLogs();
    printf("Preserved %zu log events\n", preservedLogs.size());
    
    for (const auto& event : preservedLogs) {
        printf("  %s\n", Diagnostics::GetInstance().FormatEvent(event).c_str());
    }
    
    printf("Log preservation example completed\n");
}

// Example 10: Uninstalling crash handlers
void ExampleUninstallHandlers() {
    printf("\n=== Example 10: Uninstalling Crash Handlers ===\n");
    
    // Initialize and install
    CrashProtection::Initialize();
    CrashProtection::Install();
    
    printf("Crash handlers installed\n");
    printf("Crash protection active: %s\n", CrashProtection::IsActive() ? "Yes" : "No");
    
    // Uninstall
    CrashProtection::Uninstall();
    
    printf("Crash handlers uninstalled\n");
    printf("Crash protection active: %s\n", CrashProtection::IsActive() ? "Yes" : "No");
    
    printf("Uninstall handlers example completed\n");
}

int main(int argc, char* argv[]) {
    printf("========================================\n");
    printf("Xraphics Crash Handler Examples\n");
    printf("========================================\n");
    
    // Initialize diagnostic system
    Diagnostics& diag = Diagnostics::GetInstance();
    if (!diag.Initialize()) {
        printf("Failed to initialize diagnostic system\n");
        return 1;
    }
    
    printf("Diagnostic system initialized\n");
    
    // Run all examples
    ExampleBasicInitialization();
    ExampleCrashCallback();
    ExampleManualCrashReport();
    ExampleRAIIHandler();
    ExampleCustomConfiguration();
    ExampleSimulatedCrashes();
    ExampleCrashProtectionInRenderLoop();
    ExampleCheckCrashDetails();
    ExamplePreserveLogs();
    ExampleUninstallHandlers();
    
    // Shutdown
    CrashProtection::Uninstall();
    diag.Shutdown();
    
    printf("\n========================================\n");
    printf("All crash handler examples completed\n");
    printf("========================================\n");
    
    return 0;
}