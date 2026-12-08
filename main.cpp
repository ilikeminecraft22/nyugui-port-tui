#include "nyuGUI.hpp"

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

int main() {
    Root app;
    app.setResizable(true)
       .setTitle("nyuGUI TUI")
       .setWidth(Dim{1.0f, 0})
       .setHeight(Dim{1.0f, 0});
    app.setBackgroundColor(fromHexRGB(0x0D1117));

    TextLabel title;
    title.setSize(Dim{1.0f, 0}, Dim{0.0f, 2})
        .setPosition(Dim{0.0f, 0}, Dim{0.0f, 0})
        .setText("nyuGUI \xE2\x80\xA2 TUI")
        .setTextColor(fromHexRGB(0xE6EDF3))
        .setBackgroundColor(fromHexRGB(0x1F6FEB))
        .setAlign("center")
        .setParent(&app);

    TextLabel status;
    status.setSize(Dim{1.0f, 0}, Dim{0.0f, 2})
        .setPosition(Dim{0.0f, 0}, Dim{1.0f, -2})
        .setText("Mouse: click & drag \xE2\x80\xA2 Tab: focus \xE2\x80\xA2 Ctrl-C: quit")
        .setTextColor(fromHexRGB(0x8B949E))
        .setBackgroundColor(fromHexRGB(0x161B22))
        .setAlign("center")
        .setParent(&app);

    ScrollingFrame list;
    list.setSize(Dim{0.44f, 0}, Dim{0.72f, 0})
        .setPosition(Dim{0.03f, 0}, Dim{0.14f, 0})
        .setBackgroundColor(fromHexRGB(0x111820))
        .setCanvasWidth(Dim{1.0f, 0})
        .setCanvasHeight(Dim{0.0f, 28})
        .setScrollSpeed(2)
        .setScrollbarThickness(1)
        .setScrollbarTrackColor(fromHexRGB(0x0D1117))
        .setScrollbarThumbColor(fromHexRGB(0x3D444D))
        .setScrollbarHoverColor(fromHexRGB(0x6E7681))
        .setScrollbarActiveColor(fromHexRGB(0x58A6FF))
        .setParent(&app);

    std::vector<std::unique_ptr<TextLabel>> items;
    auto addItem = [&](const std::string& text) {
        auto item = std::make_unique<TextLabel>();
        const int row = static_cast<int>(items.size());
        list.setCanvasHeight(Dim{0.0f, std::max(28, row + 2)});
        item->setSize(Dim{1.0f, 0}, Dim{0.0f, 1})
            .setPosition(Dim{0.0f, 0}, Dim{0.0f, row})
            .setText("  " + text)
            .setTextColor(fromHexRGB(0xC9D1D9))
            .setBackgroundColor(fromHexRGB(row % 2 ? 0x111820 : 0x161B22))
            .setAlign("left")
            .setParent(&list);
        items.push_back(std::move(item));
    };

    for (int i = 1; i <= 24; ++i) {
        addItem("Scrollable row " + std::to_string(i) +
                "  \xE2\x80\x94  wheel or drag the bar");
    }

    TextInput input;
    input.setSize(Dim{0.45f, 0}, Dim{0.0f, 3})
        .setPosition(Dim{0.52f, 0}, Dim{0.14f, 0})
        .setTextColor(fromHexRGB(0xE6EDF3))
        .setBackgroundColor(fromHexRGB(0x0D1117))
        .setFocusedBackgroundColor(fromHexRGB(0x161B22))
        .setHoverBackgroundColor(fromHexRGB(0x121820))
        .setBorderColor(fromHexRGB(0x30363D))
        .setFocusedBorderColor(fromHexRGB(0x58A6FF))
        .setCursorColor(fromHexRGB(0x58A6FF))
        .setPlaceholder("Type here, then press Enter")
        .setMaxLength(64)
        .setParent(&app);

    input.setOnSubmit([&](const std::string& value) {
        status.setText(value.empty()
            ? "Submitted an empty input"
            : "Submitted: " + value);
    });

    TextButton button;
    button.setSize(Dim{0.45f, 0}, Dim{0.0f, 3})
        .setPosition(Dim{0.52f, 0}, Dim{0.34f, 0})
        .setText("Click Me!")
        .setTextColor(fromHexRGB(0xE6EDF3))
        .setBackgroundColor(fromHexRGB(0x21262D))
        .setHoverColor(fromHexRGB(0x30363D))
        .setPressedColor(fromHexRGB(0x1F6FEB))
        .setParent(&app);

    int clicks = 0;
    button.setOnClick([&] {
        ++clicks;
        addItem("Button click #" + std::to_string(clicks));
        status.setText("Button clicked " + std::to_string(clicks) +
                       " time(s) \xE2\x80\x94 row added to the list");
    });

    Slider slider;
    slider.setSize(Dim{0.45f, 0}, Dim{0.0f, 3})
        .setPosition(Dim{0.52f, 0}, Dim{0.50f, 0})
        .setBackgroundColor(fromHexRGB(0x0D1117))
        .setRange(0.0f, 100.0f)
        .setValue(35.0f)
        .setStep(1.0f)
        .setTrackHeight(1)
        .setThumbRadius(1)
        .setTrackColor(fromHexRGB(0x30363D))
        .setFillColor(fromHexRGB(0x58A6FF))
        .setThumbColor(fromHexRGB(0xC9D1D9))
        .setThumbHoverColor(fromHexRGB(0xFFFFFF))
        .setThumbActiveColor(fromHexRGB(0x58A6FF))
        .setParent(&app);

    TextLabel sliderLabel;
    sliderLabel.setSize(Dim{0.45f, 0}, Dim{0.0f, 1})
        .setPosition(Dim{0.52f, 0}, Dim{0.50f, 3})
        .setText("Value: 35")
        .setTextColor(fromHexRGB(0x8B949E))
        .setBackgroundColor(fromHexRGB(0x0D1117))
        .setAlign("left")
        .setParent(&app);

    slider.setOnChange([&](float value) {
        sliderLabel.setText("Value: " + std::to_string(static_cast<int>(value)));
    });

    ImageLabel image;
    image.setSize(Dim{0.20f, 0}, Dim{0.0f, 6})
        .setPosition(Dim{0.52f, 0}, Dim{0.68f, 0})
        .setBackgroundColor(fromHexRGB(0x161B22))
        .setImage("assets/nyu.ppm")
        .setScaleMode(ScaleMode::Fit)
        .setParent(&app);

    TextLabel help;
    help.setSize(Dim{0.22f, 0}, Dim{0.0f, 6})
        .setPosition(Dim{0.75f, 0}, Dim{0.68f, 0})
        .setText(" TUI port")
        .setTextColor(fromHexRGB(0x8B949E))
        .setBackgroundColor(fromHexRGB(0x111820))
        .setAlign("left")
        .setParent(&app);

    app.run();
    return 0;
}
