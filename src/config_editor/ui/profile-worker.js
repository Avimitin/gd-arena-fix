import {analyzeCapture} from "./profile-analysis.js";

self.onmessage = ({data}) => {
    try {
        self.postMessage(analyzeCapture(new TextDecoder().decode(data)));
    } catch {
        self.postMessage(null);
    }
};
