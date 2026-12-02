using Okay;
using System.Collections.Generic;

// Pulser: every `interval` seconds it changes the cube's size and says so in the Console.
// Okay.Timer.Every runs a method again and again on the scene's clock, until the object is removed.
public class Pulser : Script
{
    // setting range=0.1..5 unit="s" tip="Seconds between steps"
    public float interval = 1f;

    List<float> sizes = new List<float> { 1f, 1.5f, 2f, 1.5f };
    Dictionary<string, int> counts = new Dictionary<string, int>();
    int step;

    void OnStart()
    {
        Pulse();
        Okay.Timer.Every(interval, Pulse);
    }

    void Pulse()
    {
        float size = sizes[step % sizes.Count];
        Okay.Transform.SetScale(new Vector3(size, size, size));
        string word;
        switch (step % 4)
        {
            case 0: word = "small"; break;
            case 2: word = "big"; break;
            default: word = "middle"; break;
        }
        if (!counts.ContainsKey(word)) counts[word] = 0;
        counts[word] += 1;
        Okay.Log($"Pulser step {step}: {word} ({size:F1}), {counts[word]} times so far");
        step++;
    }
}
