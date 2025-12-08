import cv2
import mediapipe as mp
import numpy as np
import requests
from time import sleep
from datetime import datetime

# --------------------
# Configurations
# --------------------
ESP32_CAM_URL = "http://192.168.8.116/capture"

# BASE_API_PATH = "http://localhost:5000/api/v1"
BASE_API_PATH = "https://teletubjed-be.vercel.app/api/v1"

SELECT_API = f"{BASE_API_PATH}/focus/select"
START_API = f"{BASE_API_PATH}/history"

UPDATE_API = f"{BASE_API_PATH}/history/"
STOP_API = f"{BASE_API_PATH}/history/stopFocus/"

GET_HISTORY_API = f"{BASE_API_PATH}/history/currentFocus/"

ID_MAP = {
    1: "692aef95577b4b1de4109ba9",
    2: "69329b44a1c3c66f8bf9310e",
    3: "69329bdca1c3c66f8bf9310f"
}

# --------------------
# MediaPipe initialization
# --------------------
mp_hands = mp.solutions.hands # type: ignore
mp_drawing = mp.solutions.drawing_utils # type: ignore


class FingerCounter:
    def __init__(self, debounce_threshold=10):
        self.START = False
        self.COUNTER = {1: 0, 2: 0, 3: 0}
        self.CANCEL = 0
        self.debounce_threshold = debounce_threshold
        self.last_sent = None
        self.history_id = None

    def count_fingers(self, hand_landmarks, handedness):
        """
        Count the number of fingers up based on hand landmarks.
        Thumb detection depends on handedness (right/left).
        """
        finger_tips_ids = [4, 8, 12, 16, 20]
        fingers = []

        # Thumb (based on hand side)
        if handedness.classification[0].label == "Right":
            if hand_landmarks.landmark[finger_tips_ids[0]].x < hand_landmarks.landmark[finger_tips_ids[0] - 1].x:
                fingers.append(1)
            else:
                fingers.append(0)
        else:  # Left hand
            if hand_landmarks.landmark[finger_tips_ids[0]].x > hand_landmarks.landmark[finger_tips_ids[0] - 1].x:
                fingers.append(1)
            else:
                fingers.append(0)

        # Other fingers
        for tip_id in finger_tips_ids[1:]:
            if hand_landmarks.landmark[tip_id].y < hand_landmarks.landmark[tip_id - 2].y:
                fingers.append(1)
            else:
                fingers.append(0)

        return sum(fingers)

    def send_finger_count(self, count):
        try:
            if count == 5 and not self.START:
                self.START = True
                print(f"[INFO] START activated")

            elif count == 0 and self.START:
                self.START = False
                print("[INFO] START deactivated")

            elif self.START and count in ID_MAP:
                self.COUNTER[count] += 1
                # Reset other counters
                for other_count in self.COUNTER:
                    if other_count != count:
                        self.COUNTER[other_count] = 0

                if self.COUNTER[count] >= self.debounce_threshold:
                    self.CANCEL = 0
                    
                    if self.last_sent != count:
                        response = requests.post(SELECT_API, json={"id": ID_MAP[count]})
                        print(f"[API] Sent count {count}, status code: {response.status_code}")

                        history_response = requests.post(START_API, json={"focusMode": ID_MAP[count]})
                        print(f"[API] Sent history for count {count}, status code: {history_response.status_code}")
                        
                        self.history_id = history_response.json().get("data", {}).get("_id", None)
                        print(f"[INFO] History ID: {self.history_id}")

                        self.COUNTER[count] = 0
                        self.last_sent = count
                        sleep(2)  # Prevent immediate re-triggering
                
            elif self.START and count == 4:
                # Reset counters if count is not valid
                for key in self.COUNTER:
                    self.COUNTER[key] = 0
                
                self.CANCEL += 1
                print(f"[INFO] CANCEL count: {self.CANCEL}")
                
                if self.CANCEL >= self.debounce_threshold:
                    self.CANCEL = 0
                    
                    if self.history_id is None:
                        history_id_response = requests.get(GET_HISTORY_API, json={})
                        print(f"[API] Could not find history ID, fetching current focus. Status code: {history_id_response.status_code}")
                        print(f"[API] Response: {history_id_response.json()}")
                        
                        self.history_id = history_id_response.json().get("data", {})
                        if self.history_id:
                            print(f"[INFO] Retrieved History ID: {self.history_id}")
                        else:
                            print("[WARN] No current focus history found.")
                            return
                    
                    response = requests.put(f"{UPDATE_API}{self.history_id}")
                    print(f"[API] Sent count {count}, status code: {response.status_code}")

                    history_response = requests.put(f"{STOP_API}{self.history_id}", json={})
                    print(f"[API] Sent history for count {count}, status code: {history_response.status_code}")
                    
                    self.last_sent = None
                    self.history_id = None
                    
                    sleep(2)  # Prevent immediate re-triggering
                    
        except Exception as e:
            print(f"[ERROR] Sending data to API: {e}")


def get_esp32_frame():
    """Fetch a frame from ESP32-CAM via HTTP and decode to OpenCV image."""
    try:
        response = requests.get(ESP32_CAM_URL, timeout=5)
        if response.status_code == 200:
            img_array = np.frombuffer(response.content, dtype=np.uint8)
            frame = cv2.imdecode(img_array, cv2.IMREAD_COLOR)
            return frame
        else:
            print(f"[ERROR] Failed to get image from ESP32-CAM, status code: {response.status_code}")
            return None
    except Exception as e:
        print(f"[ERROR] Exception fetching ESP32-CAM image: {e}")
        return None


def main():
    finger_counter = FingerCounter(debounce_threshold=5)

    with mp_hands.Hands(
        max_num_hands=1,
        min_detection_confidence=0.8,
        min_tracking_confidence=0.7
    ) as hands:

        print("[INFO] Starting ESP32-CAM finger count detection. Press ESC to quit.")
        
        start_time = None

        while True:
            frame = get_esp32_frame()
            
            if frame is not None:
                frame = cv2.rotate(frame, cv2.ROTATE_90_COUNTERCLOCKWISE)
            else:
                # Retry after short delay if no frame
                sleep(0.1)
                continue

            # Flip if needed (depends on your camera orientation)
            frame = cv2.flip(frame, 1)

            frame_rgb = cv2.cvtColor(frame, cv2.COLOR_BGR2RGB)
            results = hands.process(frame_rgb)

            finger_count = 0
            if results.multi_hand_landmarks and results.multi_handedness:
                for hand_landmarks, handedness in zip(results.multi_hand_landmarks, results.multi_handedness):
                    finger_count = finger_counter.count_fingers(hand_landmarks, handedness)
                    mp_drawing.draw_landmarks(frame, hand_landmarks, mp_hands.HAND_CONNECTIONS)

                    cv2.putText(frame, f"Fingers: {finger_count}", (10, 50),
                                cv2.FONT_HERSHEY_SIMPLEX, 1.5, (0, 255, 0), 3)

                    finger_counter.send_finger_count(finger_count)
                    
                    start_time = datetime.now()  # Reset start time on successful detection
            
            elif start_time is not None and (datetime.now() - start_time).seconds > 20:
                start_time = None
                finger_counter.send_finger_count(0) # Send cancel signal
                print("[INFO] No hand detected for 20 seconds, resetting state.")

            cv2.imshow("Finger Count Detection - ESP32-CAM", frame)

            if cv2.waitKey(1) & 0xFF == 27:  # ESC key to exit
                print("[INFO] Exiting program...")
                break

    cv2.destroyAllWindows()


if __name__ == "__main__":
    main()
