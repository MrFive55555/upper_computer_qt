# Project Flowchart

## Runtime Flow

```mermaid
flowchart TD
    A["Sensor device"] -->|WebSocket JSON packets| B["WebSocketDataServer"]
    B --> C{"Packet type == data?"}
    C -->|No| C1["Ignore packet"]
    C -->|Yes| D["Parse payload array"]
    D --> E["Map physical channels\nCH0 -> CH1 dot\nCH1 -> CH2 dash"]
    E --> F["QVector<SensorSample>"]

    F --> G["DataLogger"]
    G --> G1["Append CSV rows"]
    G1 --> G2{"Batch count reached?"}
    G2 -->|Yes| G3["Flush CSV"]
    G2 -->|No| G4["Keep file open"]

    F --> H["MainWindow::appendSampleToPlot"]
    H --> H1["Update CH1/CH2 plot buffers"]

    F --> I["MorseRecognizer::updatePoint"]
    I --> J{"CH1 and CH2 frame complete?"}
    J -->|No| J1["Wait for other channel"]
    J -->|Yes| K{"Baseline ready?"}
    K -->|No| K1["Collect baseline frame"]
    K1 --> K2{"300 frames collected?"}
    K2 -->|No| J1
    K2 -->|Yes| K3["Calculate baseline and noise std"]
    K3 --> L["Running recognition"]

    K -->|Yes| L
    L --> M["Median smooth signal"]
    M --> N["Update baseline inside quiet band"]
    N --> O["Detect peak candidate"]
    O --> P{"Pass threshold,\nlocal max,\nprominence,\nmin delta?"}
    P -->|No| Q["No symbol this frame"]
    P -->|Yes| R["Add peak candidate"]
    R --> S["Crosstalk cluster"]
    S --> T["Choose strongest channel"]
    T --> U["Append '.' or '-'"]
    U --> V["Update current Morse sequence"]

    V --> W{"Letter timeout?"}
    W -->|Yes| X["Decode and commit character"]
    W -->|No| Y["Keep current sequence"]
    X --> Z{"Word timeout?"}
    Y --> Z
    Z -->|Yes| Z1["Append space"]
    Z -->|No| Z2["Continue"]

    H1 --> AA["SignalPlotWidget"]
    V --> AA
    X --> AB["Character log"]
    Z1 --> AB

    AC["QTimer refresh"] --> AD["MainWindow::refreshUi"]
    AD --> AE["Get MorseSnapshot"]
    AE --> AA
    AE --> AB
    AE --> AF["Status label"]
```

## Module Relationship

```mermaid
flowchart LR
    subgraph UI["UI layer"]
        MainWindow["MainWindow"]
        SignalPlotWidget["SignalPlotWidget"]
    end

    subgraph Service["Service layer"]
        WebSocketDataServer["WebSocketDataServer"]
        DataLogger["DataLogger"]
    end

    subgraph Domain["Domain layer"]
        MorseRecognizer["MorseRecognizer"]
        RecognitionSettings["RecognitionSettings"]
        SensorSample["SensorSample"]
    end

    subgraph Config["Shared configuration"]
        AppConstants["AppConstants"]
    end

    WebSocketDataServer -->|emits samplesReceived| MainWindow
    MainWindow --> DataLogger
    MainWindow --> MorseRecognizer
    MainWindow --> SignalPlotWidget
    MainWindow --> RecognitionSettings
    MorseRecognizer --> RecognitionSettings
    WebSocketDataServer --> SensorSample
    DataLogger --> SensorSample
    MorseRecognizer --> SensorSample
    AppConstants --> WebSocketDataServer
    AppConstants --> DataLogger
    AppConstants --> MorseRecognizer
    AppConstants --> SignalPlotWidget
```

## Recognition Decision Flow

```mermaid
flowchart TD
    A["Receive complete CH1/CH2 frame"] --> B{"Collecting baseline?"}
    B -->|Yes| C["Store frame as quiet baseline sample"]
    C --> D{"Enough baseline samples?"}
    D -->|No| A
    D -->|Yes| E["Compute baseline mean and noise std"]
    E --> F["Enter RUNNING state"]

    B -->|No| F
    F --> G["Apply 3-point median smoothing"]
    G --> H{"Smoothed value inside quiet band?"}
    H -->|Yes| I["Update baseline by EMA"]
    H -->|No| J["Keep baseline unchanged"]
    I --> K["Calculate adaptive threshold"]
    J --> K
    K --> L{"Signal returned below rearm level?"}
    L -->|Yes| M["Arm peak detector"]
    L -->|No| N["Keep current armed state"]
    M --> O["Check candidate peak"]
    N --> O

    O --> P{"Peak detector armed?"}
    P -->|No| Q["Reject"]
    P -->|Yes| R{"Above threshold?"}
    R -->|No| Q
    R -->|Yes| S{"Local maximum?"}
    S -->|No| Q
    S -->|Yes| T{"Prominence enough?"}
    T -->|No| Q
    T -->|Yes| U{"Delta above minimum?"}
    U -->|No| Q
    U -->|Yes| V["Create peak candidate"]
    V --> W["Cluster nearby CH1/CH2 candidates"]
    W --> X["Select strongest candidate"]
    X --> Y["Append dot or dash"]
    Y --> Z{"Letter gap timeout?"}
    Z -->|Yes| AA["Commit decoded character"]
    Z -->|No| AB["Wait for next symbol"]
```
