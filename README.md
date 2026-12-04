# nyc-rat-watch

## About
**NYC Rat Watch** is a tangible notification system that displays NYC rat sightings using data from the NYC 311 API. An ESP32 connects to WiFi to retrieve sighting data and displays citywide counts, borough comparisons, and nearby reports on its built-in screen. A servo-driven indicator translates the data into physical movement, housed in a custom 3D-printed enclosure. The enclosure and servo horn are inspired by the NYC Subway and Pizza Rat meme.

**[Blog Post](tbd)**

---

## Demo
<p>
  <img src="media/nyc-rat-watch-demo.gif" alt="demo video" width="300">
</p>

[Full Video](https://youtube.com/shorts/BRPpiOziKe4?is=Tw6kfTSUW_6mvlJo)

## Design Goals
- Retrieve and display current NYC 311 data on the ESP32
- Servo horn points toward information on the ESP32 physically representing the data
- Extend enclosure which fits all components together to be reminiscent of NYC subway
- Servo horn fits the theme of the enclosure and overall project with a rat holding a pizza slice
- Users can easily navigate between 3 different screens to see relevant rat sighting information
- Each button on the ESP32 serves a distinct purpose

---

## Installation & Reproduction

### Hardware
- ESP32 TTGO T-Display
- Servo Motor (SG90 microservo)
- USB-C cable
- Computer running Arduino IDE
- 3x Female / Male wires

### Software
- Arduino IDE

### Running the Project
1) **Print the STL files** Add color as desired
2) **Press fit the servo horn onto the servo motor** Can adjust position later to line up with the display
3) **Connect the ESP32 with the servo motor using the wires**
4) **Upload the sketch to ESP32 in Arduino IDE** Make sure to swap out YOUR_WIFI and YOUR_WIFI_PASSWORD for the actual values
5) **Slide the ESP32 and servo motor into place**
6) **Press the buttons to navigate** R button navigates between screens and L button navigates within the same screen
