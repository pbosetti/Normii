# Purpose

Add to this project the support for using an Arduino Nesso N1 in place of the Norwii controller, exploiting its buttons and the touch screen. On the macOS side, we reuse (and extend) the existing app.

# Nesso N1

Implement the board firmware suitable for interfacing with the macOS app over BLE.

## Functionality

* **pointer control** use the interlan 6-DoF IMU to stream pointer location data, possibly exploiting all channels to improve accuracy and reduce drift (Kalman?)
* **buttons**
  * the front, yellow button continuous press enables the laser mouse control; double click switches to magnifying lens mode
  * with the Nesso in portrait mode and the yellow button on the top, slide left and right to send left and right arrow key events, respectively
  * lateral button on the left side of the Nesso toggles mouse mode: the touch screen (landscape, with yellow button to the left) is used to control the mouse pointer, and the yellow button is used to send left click events
* **screen** The display shall show the current mode (large) and the battery status (as icon), and possibly other information (e.g. pointer coordinates, IMU data, etc.) in smaller font. In mouse mode swiping controls the mouse position, tapping on the right/left half of the screen sends a right/left click event. In pointer mode, swiping up/down acts as the programmable keys i the original Norwii controller.
* **BLE** The Nesso device shall advertise itself as a BLE HMI device, so taht it can be used as the original Norwii controller is.

## macOS Normii app

## Functionality
Menu has a top toggle between the Norwii and Nesso modes. 

In Nesso mode, a dropdown menu allows to select the Nesso device to connect to. The app will then display the current mode, battery status, and pointer coordinates. The app will also handle the incoming data from the Nesso device and translate it into appropriate actions on the macOS side.

The rest of the app shall behave similarly to the original Normii app.